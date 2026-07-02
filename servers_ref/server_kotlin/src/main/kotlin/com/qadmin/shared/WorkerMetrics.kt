package com.qadmin.shared

import com.zaxxer.hikari.HikariDataSource
import org.springframework.stereotype.Component
import java.io.File
import java.lang.management.ManagementFactory
import java.time.OffsetDateTime
import java.time.ZoneOffset
import java.time.temporal.ChronoUnit
import javax.sql.DataSource

// Worker 指标采样：对齐 Go monitor_service.go 的 worker 快照口径（四端 monitor 趋势图可比）。
// CPU 用进程 CPU 时间增量(不除核数)，与 Go/Rust 的 /proc utime+stime 口径一致；
// [人工决策-2026-06-14 03:36:04] 指标严格对齐三端：Linux 读 /proc 取 RSS，CPU 用进程 CPU 时间不除核数。
@Component
class WorkerMetrics(private val dataSource: DataSource) {

    val startTimeMs = System.currentTimeMillis()
    private val osBean = ManagementFactory.getOperatingSystemMXBean() as? com.sun.management.OperatingSystemMXBean
    private val memBean = ManagementFactory.getMemoryMXBean()
    private val gcBeans = ManagementFactory.getGarbageCollectorMXBeans()
    private val isLinux = System.getProperty("os.name").lowercase().contains("linux")

    @Volatile private var lastCpuNanos = osBean?.processCpuTime ?: 0L
    @Volatile private var lastCpuWallNanos = System.nanoTime()
    @Volatile private var lastGcTime = 0L
    @Volatile private var maxGcPauseMs = 0.0

    // 调度延迟探针：守护线程每 100ms 测量一次过冲，环形缓冲 100 个样本（对齐 Go scheduleLatencyProbe）
    private val schedBuf = LongArray(100)
    @Volatile private var schedIdx = 0
    @Volatile private var schedLen = 0
    private val schedLock = Any()

    // 趋势历史（最多 180 个样本，约 30 分钟）
    private val trendLock = Any()
    private val eventLoopHistory = ArrayDeque<Map<String, Any?>>()
    private val memoryHistory = ArrayDeque<Map<String, Any?>>()
    private val mysqlPoolHistory = ArrayDeque<Map<String, Any?>>()

    init {
        val t = Thread({
            while (true) {
                val start = System.nanoTime()
                try { Thread.sleep(100) } catch (e: InterruptedException) { return@Thread }
                val overshootMicros = (System.nanoTime() - start) / 1000 - 100_000
                synchronized(schedLock) {
                    schedBuf[schedIdx % schedBuf.size] = overshootMicros.coerceAtLeast(0)
                    schedIdx++
                    if (schedLen < schedBuf.size) schedLen++
                }
            }
        }, "qadmin-sched-probe")
        t.isDaemon = true
        t.start()
    }

    fun nowRfc3339(): String =
        OffsetDateTime.now(ZoneOffset.UTC).truncatedTo(ChronoUnit.SECONDS).toString()

    fun uptimeSeconds(): Long = (System.currentTimeMillis() - startTimeMs) / 1000

    // 进程 CPU 占用%（增量/墙钟，不除核数）
    private fun cpuPercent(): Double {
        val bean = osBean ?: return 0.0
        val cpu = bean.processCpuTime
        val wall = System.nanoTime()
        val dCpu = cpu - lastCpuNanos
        val dWall = wall - lastCpuWallNanos
        lastCpuNanos = cpu
        lastCpuWallNanos = wall
        if (dWall <= 0 || dCpu < 0) return 0.0
        return Math.round(dCpu.toDouble() / dWall.toDouble() * 100 * 100) / 100.0
    }

    // Linux 读 /proc/self/status VmRSS（字节）；非 Linux 回退堆已用
    private fun rssBytes(): Long {
        if (isLinux) {
            val kb = runCatching {
                File("/proc/self/status").useLines { lines ->
                    lines.firstOrNull { it.startsWith("VmRSS:") }
                        ?.filter { it.isDigit() }?.toLongOrNull()
                }
            }.getOrNull()
            if (kb != null) return kb * 1024
        }
        return memBean.heapMemoryUsage.used
    }

    private fun schedPercentiles(): Map<String, Int> {
        val (n, buf) = synchronized(schedLock) {
            val len = schedLen
            val copy = LongArray(len)
            if (len == schedBuf.size) {
                for (i in 0 until len) copy[i] = schedBuf[(schedIdx + i) % len]
            } else {
                System.arraycopy(schedBuf, 0, copy, 0, len)
            }
            len to copy
        }
        if (n == 0) return mapOf("mean" to 0, "p50" to 0, "p99" to 0, "max" to 0)
        buf.sort()
        val sum = buf.sum()
        fun ms(v: Long) = Math.round(v / 1000.0).toInt()
        return mapOf(
            "mean" to Math.round(sum.toDouble() / n / 1000.0).toInt(),
            "p50" to ms(buf[(n - 1) * 50 / 100]),
            "p99" to ms(buf[(n - 1) * 99 / 100]),
            "max" to ms(buf[n - 1]),
        )
    }

    private fun mysqlPool(): Map<String, Any> {
        val hikari = dataSource as? HikariDataSource
        val mx = hikari?.hikariPoolMXBean
        return if (mx != null) mapOf(
            "total" to mx.totalConnections,
            "free" to mx.idleConnections,
            "queued" to mx.threadsAwaitingConnection,
            "limit" to hikari.maximumPoolSize,
        ) else mapOf("total" to 0, "free" to 0, "queued" to 0, "limit" to 0)
    }

    private fun gcStats(): Map<String, Any> {
        var count = 0L
        var time = 0L
        for (b in gcBeans) {
            if (b.collectionCount > 0) count += b.collectionCount
            if (b.collectionTime > 0) time += b.collectionTime
        }
        val lastPause = (time - lastGcTime).coerceAtLeast(0).toDouble()
        lastGcTime = time
        if (lastPause > maxGcPauseMs) maxGcPauseMs = lastPause
        return mapOf(
            "majorCount" to count,
            "minorCount" to 0,
            "lastPauseMs" to lastPause,
            "maxPauseMs" to maxGcPauseMs,
            "totalPauseMs" to time,
        )
    }

    // 进程级指标快照（对齐 Go getWorkerMetricSnapshot 的字段结构）
    fun metricSnapshot(): Map<String, Any> {
        val heap = memBean.heapMemoryUsage
        val nonHeap = memBean.nonHeapMemoryUsage
        val pool = mysqlPool()
        return linkedMapOf(
            "memory" to linkedMapOf(
                "rss" to rssBytes(),
                "heapUsed" to heap.used,
                "heapTotal" to heap.committed,
                "heapSizeLimit" to (if (heap.max > 0) heap.max else heap.committed),
                "external" to nonHeap.used,
                "arrayBuffers" to 0,
            ),
            "cpu" to mapOf("percent" to cpuPercent()),
            "uptime" to uptimeSeconds(),
            "handles" to Thread.activeCount(),
            "eventLoop" to schedPercentiles(),
            "mysql" to pool,
            "mysqlPools" to mapOf("default" to pool),
            "gc" to gcStats(),
        )
    }

    // 记录一次趋势采样并返回 trends 快照（eventLoop/memory/mysqlPool）
    fun recordTrendSample(): Map<String, Any> {
        val now = System.currentTimeMillis()
        val snap = metricSnapshot()
        @Suppress("UNCHECKED_CAST") val mem = snap["memory"] as Map<String, Any>
        @Suppress("UNCHECKED_CAST") val el = snap["eventLoop"] as Map<String, Any>
        @Suppress("UNCHECKED_CAST") val pool = snap["mysql"] as Map<String, Any>
        synchronized(trendLock) {
            push(eventLoopHistory, linkedMapOf("timestamp" to now, "mean" to el["mean"], "p50" to el["p50"], "p99" to el["p99"], "max" to el["max"]))
            push(memoryHistory, linkedMapOf("timestamp" to now, "rss" to mem["rss"], "heapUsed" to mem["heapUsed"], "heapTotal" to mem["heapTotal"]))
            push(mysqlPoolHistory, linkedMapOf("timestamp" to now, "total" to pool["total"], "free" to pool["free"], "queued" to pool["queued"]))
            return trendsSnapshot()
        }
    }

    fun trendsSnapshot(): Map<String, Any> = synchronized(trendLock) {
        linkedMapOf(
            "eventLoop" to eventLoopHistory.toList(),
            "memory" to memoryHistory.toList(),
            "mysqlPool" to mysqlPoolHistory.toList(),
        )
    }

    private fun push(dq: ArrayDeque<Map<String, Any?>>, item: Map<String, Any?>) {
        dq.addLast(item)
        while (dq.size > 180) dq.removeFirst()
    }
}
