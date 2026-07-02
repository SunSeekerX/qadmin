package com.qadmin.modules.monitor.server

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.shared.RedisKeys
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.RedisCallback
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.jdbc.core.JdbcTemplate
import org.springframework.stereotype.Service
import java.io.File
import java.lang.management.ManagementFactory
import java.net.InetAddress
import java.net.NetworkInterface

// 系统监控服务（对齐 server_go monitor_service.go）：server/dashboard/mysql/redis/resource。
// Linux 读 /proc 取 CPU/内存/负载，非 Linux 用 JVM MXBean 兜底；mysql 走 JdbcTemplate；redis 走 INFO/DBSIZE/SCAN。
@Service
class MonitorService(
    private val jdbc: JdbcTemplate,
    private val redis: StringRedisTemplate,
    private val mapper: ObjectMapper,
) {
    private val log = LoggerFactory.getLogger(javaClass)

    private val startTimeMs = System.currentTimeMillis()
    private val isLinux = System.getProperty("os.name").lowercase().contains("linux")
    private val osBean = ManagementFactory.getOperatingSystemMXBean()
    private val memBean = ManagementFactory.getMemoryMXBean()

    // ========== Dashboard 聚合（含 cluster） ==========

    fun getDashboard(cluster: Map<String, Any?>): Map<String, Any?> = linkedMapOf(
        "server" to getServerInfo(),
        "mysql" to getMysqlStatus(),
        "redis" to getRedisInfoPayload(),
        "process" to getProcessInfo(),
        "cluster" to cluster,
    )

    // ========== Server Info ==========

    fun getServerInfo(): Map<String, Any?> = linkedMapOf(
        "cpu" to getCpuInfo(),
        "mem" to getMemInfo(),
        "sys" to getSysInfo(),
        "sysFiles" to getDiskInfo(),
        "node" to getRuntimeInfo(),
    )

    private fun getCpuInfo(): Map<String, Any?> {
        val brand = readCpuBrand()
        val cores = osBean.availableProcessors
        val (user, sys, idle) = readCpuUsagePercent()
        return linkedMapOf(
            "brand" to brand,
            "cpuNum" to cores,
            "physicalCores" to cores,
            "used" to String.format("%.2f", user),
            "sys" to String.format("%.2f", sys),
            "free" to String.format("%.2f", idle),
        )
    }

    private fun getMemInfo(): Map<String, Any?> {
        val (total, free, available) = readProcMeminfo()
        val effectiveTotal = if (total > 0) total else Runtime.getRuntime().maxMemory()
        val effectiveAvail = if (total > 0) available else Runtime.getRuntime().freeMemory()
        val used = (effectiveTotal - effectiveAvail).coerceAtLeast(0)
        val usage = if (effectiveTotal > 0) used.toDouble() / effectiveTotal.toDouble() * 100 else 0.0
        fun toGB(bytes: Long) = String.format("%.2f", bytes.toDouble() / (1024 * 1024 * 1024))
        return linkedMapOf(
            "total" to toGB(effectiveTotal),
            "used" to toGB(used),
            "free" to toGB(if (total > 0) free else effectiveAvail),
            "usage" to String.format("%.2f", usage),
        )
    }

    private fun getSysInfo(): Map<String, Any?> {
        val hostname = runCatching { InetAddress.getLocalHost().hostName }.getOrDefault("unknown")
        return linkedMapOf(
            "computerName" to hostname,
            "osName" to System.getProperty("os.name"),
            "computerIp" to getLocalIp(),
            "osArch" to System.getProperty("os.arch"),
        )
    }

    // 磁盘信息：JVM File.roots 各分区（对齐 Go DiskInfo 字段）
    private fun getDiskInfo(): List<Map<String, Any?>> {
        val result = ArrayList<Map<String, Any?>>()
        for (root in File.listRoots()) {
            val total = root.totalSpace
            if (total <= 0) continue
            val free = root.usableSpace
            val used = total - free
            val usage = if (total > 0) used.toDouble() / total.toDouble() * 100 else 0.0
            fun toGB(bytes: Long) = String.format("%.2f", bytes.toDouble() / (1024 * 1024 * 1024))
            result.add(
                linkedMapOf(
                    "dirName" to root.absolutePath,
                    "sysTypeName" to "",
                    "typeName" to "",
                    "total" to toGB(total),
                    "free" to toGB(free),
                    "used" to toGB(used),
                    "usage" to String.format("%.2f", usage),
                ),
            )
        }
        return result
    }

    private fun getRuntimeInfo(): Map<String, Any?> {
        val uptimeSecs = (System.currentTimeMillis() - startTimeMs) / 1000
        val days = uptimeSecs / 86400
        val hours = (uptimeSecs % 86400) / 3600
        val minutes = (uptimeSecs % 3600) / 60
        return linkedMapOf(
            "version" to ("JDK " + System.getProperty("java.version")),
            "uptime" to "${days}天${hours}小时${minutes}分钟",
            "cwd" to System.getProperty("user.dir"),
            "numGoroutine" to Thread.activeCount(),
            "loadAvg" to readLoadAvg(),
        )
    }

    // ========== MySQL Status ==========

    fun getMysqlStatus(): Map<String, Any?> {
        val result = LinkedHashMap<String, Any?>(
            linkedMapOf(
                "version" to "",
                "uptime" to "",
                "uptimeSeconds" to 0,
                "connections" to 0,
                "maxConnections" to 0,
                "threadsRunning" to 0,
                "queries" to 0,
                "slowQueries" to 0,
                "tableCount" to 0,
            ),
        )

        runCatching {
            result["version"] = jdbc.queryForObject("SELECT VERSION()", String::class.java)
        }.onFailure { log.warn("获取 MySQL 版本失败", it) }

        runCatching {
            val rows = jdbc.queryForList(
                "SHOW GLOBAL STATUS WHERE Variable_name IN ('Uptime','Threads_connected','Threads_running','Questions','Slow_queries')",
            )
            for (row in rows) {
                val name = row["Variable_name"]?.toString() ?: continue
                val value = row["Value"]?.toString()?.toIntOrNull() ?: 0
                when (name) {
                    "Uptime" -> {
                        result["uptimeSeconds"] = value
                        val d = value / 86400
                        val h = (value % 86400) / 3600
                        val m = (value % 3600) / 60
                        result["uptime"] = "${d}天${h}小时${m}分钟"
                    }
                    "Threads_connected" -> result["connections"] = value
                    "Threads_running" -> result["threadsRunning"] = value
                    "Questions" -> result["queries"] = value
                    "Slow_queries" -> result["slowQueries"] = value
                }
            }
        }.onFailure { log.warn("获取 MySQL 状态变量失败", it) }

        runCatching {
            val row = jdbc.queryForList("SHOW VARIABLES LIKE 'max_connections'").firstOrNull()
            result["maxConnections"] = row?.get("Value")?.toString()?.toIntOrNull() ?: 0
        }.onFailure { log.warn("获取 MySQL 最大连接数失败", it) }

        runCatching {
            result["tableCount"] = jdbc.queryForObject(
                "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema = DATABASE()", Int::class.java,
            ) ?: 0
        }.onFailure { log.warn("获取 MySQL 表数量失败", it) }

        return result
    }

    // ========== Redis Info ==========

    fun getRedisInfoPayload(): Map<String, Any?> {
        var dbSize = 0L
        var infoMap: Map<String, String> = emptyMap()
        runCatching {
            redis.execute(RedisCallback { conn ->
                dbSize = conn.serverCommands().dbSize() ?: 0L
                infoMap = parseRedisInfo(conn.serverCommands().info())
                null
            })
        }.onFailure { log.warn("获取 Redis INFO/DBSIZE 失败", it) }

        val hits = infoMap["keyspace_hits"]?.toIntOrNull() ?: 0
        val misses = infoMap["keyspace_misses"]?.toIntOrNull() ?: 0
        val commandStats = listOf(
            mapOf("name" to "命中成功", "value" to hits),
            mapOf("name" to "命中失败", "value" to misses),
        )
        val maxMem = infoMap["maxmemory_human"].takeUnless { it.isNullOrEmpty() } ?: "0B"

        val info = linkedMapOf(
            "redis_version" to (infoMap["redis_version"] ?: ""),
            "redis_mode" to (infoMap["redis_mode"] ?: ""),
            "tcp_port" to (infoMap["tcp_port"] ?: ""),
            "connected_clients" to (infoMap["connected_clients"] ?: ""),
            "uptime_in_days" to (infoMap["uptime_in_days"] ?: ""),
            "used_memory_human" to (infoMap["used_memory_human"] ?: ""),
            "used_cpu_user_children" to (infoMap["used_cpu_user_children"] ?: ""),
            "maxmemory_human" to maxMem,
            "aof_enabled" to (infoMap["aof_enabled"] ?: ""),
            "rdb_last_bgsave_status" to (infoMap["rdb_last_bgsave_status"] ?: ""),
            "instantaneous_input_kbps" to (infoMap["instantaneous_input_kbps"] ?: ""),
            "instantaneous_output_kbps" to (infoMap["instantaneous_output_kbps"] ?: ""),
        )

        return linkedMapOf(
            "dbSize" to dbSize,
            "commandStats" to commandStats,
            "info" to info,
        )
    }

    // ========== Process Info ==========

    private fun getProcessInfo(): Map<String, Any?> {
        val heap = memBean.heapMemoryUsage
        val nonHeap = memBean.nonHeapMemoryUsage
        val gcBeans = ManagementFactory.getGarbageCollectorMXBeans()
        var gcCount = 0L
        var gcTime = 0L
        for (b in gcBeans) {
            if (b.collectionCount > 0) gcCount += b.collectionCount
            if (b.collectionTime > 0) gcTime += b.collectionTime
        }
        return linkedMapOf(
            "memoryRss" to readProcessRssBytes(),
            "heapUsed" to heap.used,
            "heapTotal" to heap.committed,
            "heapSys" to (if (heap.max > 0) heap.max else heap.committed),
            "numGoroutine" to Thread.activeCount(),
            "numGC" to gcCount,
            "gcPauseTotal" to gcTime,
            "uptime" to ((System.currentTimeMillis() - startTimeMs) / 1000),
        )
    }

    // ========== 资源监控：表大小 ==========

    // 优先读 sys_table_size_snapshot 最新快照，无快照则 information_schema 实时算（对齐 Go GetLatestTableSizes）
    fun getLatestTableSizes(): List<Map<String, Any?>> {
        runCatching {
            val latest = jdbc.queryForList(
                "SELECT MAX(snapshot_at) AS snapshotAt FROM sys_table_size_snapshot",
            ).firstOrNull()?.get("snapshotAt")
            if (latest != null) {
                val snapshots = jdbc.queryForList(
                    """
                    SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows,
                           data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb
                    FROM sys_table_size_snapshot
                    WHERE snapshot_at = ?
                    ORDER BY CAST(data_size_mb AS DECIMAL(12,2)) DESC, table_name ASC
                    """.trimIndent(),
                    latest,
                )
                if (snapshots.isNotEmpty()) {
                    return snapshots.map { row ->
                        linkedMapOf(
                            "snapshotAt" to row["snapshotAt"],
                            "tableName" to row["tableName"],
                            "tableRows" to row["tableRows"],
                            "dataSizeMb" to row["dataSizeMb"],
                            "indexSizeMb" to row["indexSizeMb"],
                        )
                    }
                }
            }
        }.onFailure { log.warn("查询最新表大小快照失败", it) }

        // 实时算
        return runCatching {
            val tables = jdbc.queryForList(
                """
                SELECT TABLE_NAME as tableName, DATA_LENGTH as dataLength,
                       INDEX_LENGTH as indexLength, TABLE_ROWS as tableRows
                FROM information_schema.TABLES
                WHERE TABLE_SCHEMA = DATABASE()
                ORDER BY DATA_LENGTH DESC, TABLE_NAME ASC
                """.trimIndent(),
            )
            tables.map { row ->
                val dataLen = (row["dataLength"] as? Number)?.toDouble() ?: 0.0
                val indexLen = (row["indexLength"] as? Number)?.toDouble() ?: 0.0
                linkedMapOf(
                    "tableName" to row["tableName"],
                    "tableRows" to ((row["tableRows"] as? Number)?.toLong() ?: 0L).toString(),
                    "dataSizeMb" to String.format("%.2f", dataLen / (1024 * 1024)),
                    "indexSizeMb" to String.format("%.2f", indexLen / (1024 * 1024)),
                )
            }
        }.getOrDefault(emptyList())
    }

    fun getTableSizeTrend(tableName: String?, days: Int): List<Map<String, Any?>> {
        val d = if (days < 1) 7 else days
        if (tableName.isNullOrBlank()) return emptyList()
        return runCatching {
            jdbc.queryForList(
                """
                SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows,
                       data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb
                FROM sys_table_size_snapshot
                WHERE table_name = ? AND snapshot_at > DATE_SUB(UTC_TIMESTAMP(), INTERVAL ? DAY)
                ORDER BY snapshot_at ASC
                """.trimIndent(),
                tableName, d,
            ).map { row ->
                linkedMapOf(
                    "snapshotAt" to row["snapshotAt"],
                    "tableName" to row["tableName"],
                    "tableRows" to row["tableRows"],
                    "dataSizeMb" to row["dataSizeMb"],
                    "indexSizeMb" to row["indexSizeMb"],
                )
            }
        }.getOrElse {
            log.warn("查询表大小趋势失败 table=$tableName", it)
            emptyList()
        }
    }

    // ========== 资源监控：Redis 内存快照 ==========

    // 读最新 Redis 内存快照（List 头部，对齐 Go GetLatestRedisMemory）；无快照返回 null
    fun getLatestRedisMemory(): Map<String, Any?>? {
        val raw = runCatching { redis.opsForList().index(RedisKeys.SYS_MEM_SNAPSHOT, 0) }.getOrNull()
        if (raw.isNullOrEmpty()) return null
        @Suppress("UNCHECKED_CAST")
        return runCatching { mapper.readValue(raw, Map::class.java) as Map<String, Any?> }.getOrNull()
    }

    // 读 Redis 内存历史（去掉 topKeys/prefixStats，对齐 Go GetRedisMemoryHistory）
    fun getRedisMemoryHistory(limit: Long): List<Map<String, Any?>> {
        val n = if (limit < 1) 24 else limit
        val items = runCatching { redis.opsForList().range(RedisKeys.SYS_MEM_SNAPSHOT, 0, n - 1) }.getOrNull()
            ?: return emptyList()
        return items.mapNotNull { item ->
            @Suppress("UNCHECKED_CAST")
            val snap = runCatching { mapper.readValue(item, Map::class.java) as Map<String, Any?> }.getOrNull()
                ?: return@mapNotNull null
            LinkedHashMap(snap).apply {
                remove("topKeys")
                remove("prefixStats")
            }
        }
    }

    // ========== /proc 与系统读取辅助 ==========

    private fun readCpuBrand(): String {
        if (!isLinux) return "Unknown"
        return runCatching {
            File("/proc/cpuinfo").useLines { lines ->
                lines.firstOrNull { it.startsWith("model name") }
                    ?.substringAfter(":")?.trim()
            }
        }.getOrNull() ?: "Unknown"
    }

    // 两次读 /proc/stat 计算 CPU 使用率（user/sys/idle 百分比）；非 Linux 返回 0/0/100
    private fun readCpuUsagePercent(): Triple<Double, Double, Double> {
        if (!isLinux) return Triple(0.0, 0.0, 100.0)
        fun read(): LongArray {
            return runCatching {
                val line = File("/proc/stat").bufferedReader().use { it.readLine() } ?: return@runCatching longArrayOf(0, 0, 0, 1)
                val fields = line.trim().split(Regex("\\s+"))
                if (fields.size < 5 || fields[0] != "cpu") return@runCatching longArrayOf(0, 0, 0, 1)
                val vals = fields.drop(1).map { it.toLongOrNull() ?: 0L }
                val total = vals.sum()
                val user = vals[0] + vals[1]
                val system = vals[2]
                var idle = vals[3]
                if (vals.size > 4) idle += vals[4]
                longArrayOf(user, system, idle, total)
            }.getOrDefault(longArrayOf(0, 0, 0, 1))
        }
        val a = read()
        Thread.sleep(200)
        val b = read()
        val dt = (b[3] - a[3]).toDouble()
        if (dt == 0.0) return Triple(0.0, 0.0, 100.0)
        return Triple(
            (b[0] - a[0]) / dt * 100,
            (b[1] - a[1]) / dt * 100,
            (b[2] - a[2]) / dt * 100,
        )
    }

    // 从 /proc/meminfo 读取系统内存（字节）：total/free/available；非 Linux 返回 0,0,0
    private fun readProcMeminfo(): Triple<Long, Long, Long> {
        if (!isLinux) return Triple(0, 0, 0)
        var total = 0L
        var free = 0L
        var available = 0L
        runCatching {
            File("/proc/meminfo").forEachLine { line ->
                val fields = line.trim().split(Regex("\\s+"))
                if (fields.size < 2) return@forEachLine
                val v = (fields[1].toLongOrNull() ?: 0L) * 1024
                when (fields[0]) {
                    "MemTotal:" -> total = v
                    "MemFree:" -> free = v
                    "MemAvailable:" -> available = v
                }
            }
        }
        return Triple(total, free, available)
    }

    private fun readLoadAvg(): List<Double> {
        if (!isLinux) {
            val la = osBean.systemLoadAverage
            return listOf(if (la >= 0) la else 0.0, 0.0, 0.0)
        }
        return runCatching {
            val fields = File("/proc/loadavg").readText().trim().split(Regex("\\s+"))
            if (fields.size < 3) listOf(0.0, 0.0, 0.0)
            else listOf(fields[0].toDouble(), fields[1].toDouble(), fields[2].toDouble())
        }.getOrDefault(listOf(0.0, 0.0, 0.0))
    }

    // 进程 RSS：Linux 读 /proc/self/status VmRSS，非 Linux 用堆已用兜底
    private fun readProcessRssBytes(): Long {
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

    private fun getLocalIp(): String {
        return runCatching {
            val interfaces = NetworkInterface.getNetworkInterfaces()
            var fallback: String? = null
            for (nif in interfaces) {
                if (!nif.isUp || nif.isLoopback) continue
                for (addr in nif.inetAddresses) {
                    if (addr.isLoopbackAddress || addr.address.size != 4) continue
                    if (addr.isLinkLocalAddress) {
                        if (fallback == null) fallback = addr.hostAddress
                        continue
                    }
                    return addr.hostAddress
                }
            }
            fallback ?: "127.0.0.1"
        }.getOrDefault("127.0.0.1")
    }

    private fun parseRedisInfo(props: java.util.Properties?): Map<String, String> {
        if (props == null) return emptyMap()
        val result = LinkedHashMap<String, String>()
        for (name in props.stringPropertyNames()) result[name] = props.getProperty(name)
        return result
    }
}
