package com.qadmin.modules.monitor.diagnostics

import com.qadmin.common.ApiException
import com.qadmin.config.AppProps
import com.qadmin.modules.system.config.ConfigEntity
import com.qadmin.modules.system.config.ConfigMapper
import com.qadmin.shared.WorkerMetrics
import com.qadmin.shared.WorkerRegistry
import com.sun.management.OperatingSystemMXBean
import jdk.jfr.Recording
import jdk.jfr.consumer.RecordingFile
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.RedisCallback
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Service
import java.lang.management.ManagementFactory
import java.nio.file.Files
import java.nio.file.Path
import java.security.SecureRandom
import java.time.Duration
import java.time.Instant
import java.time.LocalDateTime
import java.time.ZoneOffset

// 系统底座级性能诊断（对齐 NestJS MonDiagnosticsService / server_java DiagnosticsService）：
// CPU 采样 / 实时实测指标 / AI 诊断报告 / 诊断 Key。
// CPU 采样用 JDK 自带 JFR（Java Flight Recorder，jdk.jfr，无第三方依赖）：采 jdk.ExecutionSample 事件，
// 按栈顶方法聚合自身耗时占比 top N。realtime/进程指标复用 com.sun.management.OperatingSystemMXBean。
// diag-key 存 sys_config(configKey=mon_diag_api_key)，公开通道开关走 AppProps.monDiagPublicEnabled。
@Service
class DiagnosticsService(
    private val workerMetrics: WorkerMetrics,
    private val workerRegistry: WorkerRegistry,
    private val redis: StringRedisTemplate,
    private val configMapper: ConfigMapper,
    private val props: AppProps,
) {

    private val log = LoggerFactory.getLogger(javaClass)
    private val osBean = ManagementFactory.getOperatingSystemMXBean() as OperatingSystemMXBean
    private val runtimeBean = ManagementFactory.getRuntimeMXBean()
    private val random = SecureRandom()

    // 同一时刻只允许一个 CPU 采样（限制并发避免叠加开销与文件竞争）
    @Volatile private var cpuProfileRunning = false

    // ========== CPU Profile（JFR 采样分析）==========

    // 采 seconds 秒：起一个 JFR Recording 只开 jdk.ExecutionSample，停后 dump 到临时文件再解析。
    // 按「栈顶方法」聚合命中次数近似自身耗时(self time)，占比 top N + 类/方法源码位置，结构对齐 NestJS runCpuProfile。
    fun runCpuProfile(seconds: Int, top: Int, includeRaw: Boolean): Map<String, Any?> {
        if (cpuProfileRunning) throw ApiException("已有 CPU 采样进行中，请稍后再试")
        cpuProfileRunning = true
        var dumpFile: Path? = null
        try {
            val t0 = System.currentTimeMillis()
            val dump = Files.createTempFile("qadmin_jfr_", ".jfr")
            dumpFile = dump
            Recording().use { recording ->
                // 只开执行采样事件，周期 10ms（每秒约 100 个样本/线程，开销低）
                recording.enable("jdk.ExecutionSample").withPeriod(Duration.ofMillis(10))
                recording.start()
                Thread.sleep(seconds * 1000L)
                recording.stop()
                recording.dump(dump)
            }
            val totalMs = (System.currentTimeMillis() - t0).toInt()

            // 按 栈顶方法(fn|loc) 聚合命中次数（栈顶=当前正在执行=自身耗时）
            val hits = LinkedHashMap<String, Long>()
            val labels = LinkedHashMap<String, Array<String>>()
            var totalSamples = 0L
            RecordingFile(dump).use { file ->
                while (file.hasMoreEvents()) {
                    val event = file.readEvent()
                    if (event.eventType.name != "jdk.ExecutionSample") continue
                    val stack = event.stackTrace ?: continue
                    val frames = stack.frames
                    if (frames.isEmpty()) continue
                    totalSamples++
                    val topFrame = frames[0]
                    val method = topFrame.method
                    val typeName = method.type?.name ?: ""
                    val fn = (if (typeName.isEmpty()) "" else "$typeName.") + method.name
                    val line = topFrame.lineNumber
                    val loc = if (typeName.isEmpty()) "" else (if (line > 0) "$typeName:$line" else typeName)
                    val key = "$fn|$loc"
                    hits[key] = (hits[key] ?: 0L) + 1
                    labels.putIfAbsent(key, arrayOf(fn, loc))
                }
            }

            val denom = if (totalSamples > 0) totalSamples else 1L
            val sorted = hits.entries.sortedByDescending { it.value }
            val hot = ArrayList<Map<String, Any?>>()
            val raw = if (includeRaw) ArrayList<Map<String, Any?>>() else null
            sorted.forEachIndexed { idx, entry ->
                val count = entry.value
                val lbl = labels[entry.key]!!
                if (idx < top) {
                    hot.add(
                        linkedMapOf(
                            "pct" to round1(count.toDouble() / denom * 100),
                            "ms" to Math.round(count.toDouble() / denom * totalMs),
                            "fn" to lbl[0],
                            "loc" to lbl[1],
                        ),
                    )
                }
                if (includeRaw) {
                    raw!!.add(
                        linkedMapOf(
                            "fn" to lbl[0],
                            "loc" to lbl[1],
                            "samples" to count,
                            "ms" to Math.round(count.toDouble() / denom * totalMs),
                        ),
                    )
                }
            }

            val result = linkedMapOf<String, Any?>(
                "workerId" to workerRegistry.workerId,
                "lang" to "kotlin",
                "pid" to pid(),
                "seconds" to seconds,
                "totalSamples" to totalSamples,
                "totalMs" to totalMs,
                "hot" to hot,
                "note" to "pct=栈顶方法命中占比(JFR ExecutionSample 近似自身耗时,不含子调用)；多 worker 部署下本结果仅代表 workerId 这一个进程，重复请求可覆盖其他 worker",
            )
            if (includeRaw) result["raw"] = raw
            return result
        } catch (e: InterruptedException) {
            Thread.currentThread().interrupt()
            throw ApiException("CPU 采样被中断")
        } catch (e: Exception) {
            log.error("[diagnostics] CPU 采样失败", e)
            throw ApiException("CPU 采样失败: ${e.message}")
        } finally {
            dumpFile?.let {
                runCatching { Files.deleteIfExists(it) }
                    .onFailure { ex -> log.warn("[diagnostics] 删除 JFR 临时文件失败 {}", dumpFile, ex) }
            }
            cpuProfileRunning = false
        }
    }

    // ========== 实时运行指标（1 秒窗口实测）==========

    // cpuPercent 用 OperatingSystemMXBean.getProcessCpuTime 差分实测（不除核数，单核 100% 为满，与 WorkerMetrics 口径一致）
    fun getRealtimeStats(): Map<String, Any?> {
        val cpuStartNs = osBean.processCpuTime
        val t0 = System.nanoTime()
        try {
            Thread.sleep(1000)
        } catch (e: InterruptedException) {
            Thread.currentThread().interrupt()
        }
        val elapsedNs = System.nanoTime() - t0
        val cpuEndNs = osBean.processCpuTime
        var cpuPercent = 0.0
        if (elapsedNs > 0 && cpuStartNs >= 0 && cpuEndNs >= 0) {
            cpuPercent = (cpuEndNs - cpuStartNs).toDouble() / elapsedNs * 100
        }
        if (cpuPercent < 0) cpuPercent = 0.0

        val heap = ManagementFactory.getMemoryMXBean().heapMemoryUsage
        val nonHeap = ManagementFactory.getMemoryMXBean().nonHeapMemoryUsage
        val memory = linkedMapOf<String, Any?>(
            "rss" to readProcessRssBytes(),
            "heapUsed" to heap.used,
            "heapTotal" to heap.committed,
            "external" to nonHeap.used,
        )

        val sysLoad = osBean.processCpuLoad
        return linkedMapOf(
            "workerId" to workerRegistry.workerId,
            "lang" to "kotlin",
            "pid" to pid(),
            "uptimeSec" to runtimeBean.uptime / 1000,
            // 进程真实 CPU 占用（单核 100% 为满）
            "cpuPercent" to round1(cpuPercent),
            // JVM 无事件循环：用 getProcessCpuLoad（全核归一 0-1）补充系统侧负载视角，对齐字段不缺位
            "processCpuLoad" to (if (sysLoad < 0) 0.0 else round3(sysLoad)),
            "memory" to memory,
        )
    }

    // /proc/self/status VmRSS（字节），非 Linux 取 0
    private fun readProcessRssBytes(): Long {
        runCatching {
            Files.readAllLines(Path.of("/proc/self/status")).forEach { line ->
                if (line.startsWith("VmRSS:")) {
                    val kb = line.filter { it.isDigit() }.toLongOrNull() ?: 0L
                    return kb * 1024
                }
            }
        }
        return 0
    }

    // ========== Redis 慢日志 ==========

    // SLOWLOG GET count：返回 [{id,timestamp,durationUs,command}]；底层命令是外部边界，做防御性解析
    fun getRedisSlowLog(count: Int): List<Map<String, Any?>> {
        val result = ArrayList<Map<String, Any?>>()
        runCatching {
            val raw = redis.execute(
                RedisCallback { conn ->
                    conn.execute("SLOWLOG", "GET".toByteArray(), count.toString().toByteArray())
                },
            )
            if (raw !is List<*>) return result
            for (entryObj in raw) {
                if (entryObj !is List<*> || entryObj.size < 4) continue
                val command = StringBuilder()
                when (val cmdObj = entryObj[3]) {
                    is List<*> -> for (part in cmdObj) {
                        if (command.isNotEmpty()) command.append(' ')
                        command.append(toStr(part))
                    }
                    else -> command.append(toStr(cmdObj))
                }
                result.add(
                    linkedMapOf(
                        "id" to toLong(entryObj[0]),
                        "timestamp" to toLong(entryObj[1]),
                        "durationUs" to toLong(entryObj[2]),
                        "command" to command.toString(),
                    ),
                )
            }
        }.onFailure { log.warn("[diagnostics] Redis SLOWLOG 获取失败", it) }
        return result
    }

    private fun toLong(v: Any?): Long = when (v) {
        is Number -> v.toLong()
        else -> toStr(v).toLongOrNull() ?: 0L
    }

    private fun toStr(v: Any?): String = when (v) {
        null -> ""
        is ByteArray -> String(v)
        else -> v.toString()
    }

    // ========== AI 诊断报告（一次拿全）==========

    fun getAiReport(): Map<String, Any?> = linkedMapOf(
        "generatedAt" to Instant.now().toString(),
        "realtime" to getRealtimeStats(),
        "metrics" to workerMetrics.metricSnapshot(),
        // server_kotlin 无慢 SQL 收集器（NestJS 专属），槽位置空保持结构对齐
        "slowQueries" to emptyList<Any?>(),
        "redisSlowLog" to getRedisSlowLog(20),
        "hint" to "cpuPercent/processCpuLoad 异常时，用 cpu-profile?seconds=10 采样定位方法级热点",
    )

    // ========== AI 诊断 Key（存 sys_config）==========

    fun getDiagKey(): String? {
        val row = findConfig()
        return row?.configValue?.takeUnless { it.isEmpty() }
    }

    fun regenerateDiagKey(): String {
        val key = "diag_" + randomHex(24)
        val now = LocalDateTime.now(ZoneOffset.UTC)
        val existing = findConfig()
        if (existing != null) {
            existing.configValue = key
            existing.updateTime = now
            configMapper.updateById(existing)
        } else {
            val config = ConfigEntity().apply {
                configName = "AI 诊断接口访问 Key"
                configKey = DIAG_KEY_CONFIG
                configValue = key
                configType = "N"
                remark = "持有者可免登录访问 /monitor/diag/*"
                createTime = now
                updateTime = now
            }
            configMapper.insert(config)
        }
        log.info("[diagnostics] AI 诊断 Key 已{}", if (existing != null) "重置" else "生成")
        return key
    }

    // 公开通道鉴权：env 关闭 → 404（对外不暴露端点存在）；key 缺失/不符 → 401
    fun assertDiagKey(key: String?) {
        if (!props.monDiagPublicEnabled) throw ApiException("Not Found", 404)
        val expected = getDiagKey()
        if (expected == null || key == null || key != expected) throw ApiException("诊断 Key 无效或未配置", 401)
    }

    private fun findConfig(): ConfigEntity? = configMapper.selectByConfigKey(DIAG_KEY_CONFIG)

    private fun pid(): Long = ProcessHandle.current().pid()

    private fun randomHex(bytes: Int): String {
        val buf = ByteArray(bytes)
        random.nextBytes(buf)
        return buf.joinToString("") { "%02x".format(it) }
    }

    private fun round1(v: Double): Double = Math.round(v * 10) / 10.0

    private fun round3(v: Double): Double = Math.round(v * 1000) / 1000.0

    companion object {
        // diag-key 的 sys_config 键名（跨后端契约逐字一致）
        private const val DIAG_KEY_CONFIG = "mon_diag_api_key"
    }
}
