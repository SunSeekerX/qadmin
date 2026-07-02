package com.qadmin.modules.monitor.job

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.config.AppProps
import com.qadmin.shared.DistributedLock
import com.qadmin.shared.RedisKeys
import org.slf4j.LoggerFactory
import org.springframework.beans.factory.annotation.Value
import org.springframework.data.redis.connection.RedisConnection
import org.springframework.data.redis.core.Cursor
import org.springframework.data.redis.core.RedisCallback
import org.springframework.data.redis.core.ScanOptions
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.jdbc.core.JdbcTemplate
import org.springframework.scheduling.annotation.Scheduled
import org.springframework.stereotype.Component
import java.time.Duration
import java.time.Instant
import java.time.LocalDateTime
import java.time.ZoneOffset
import java.time.temporal.ChronoUnit
import java.util.Properties

// 系统级固定 cron（Kotlin 接管全部 cron，作后台主力）。
// 多端只跑一次靠分布式锁（与 NestJS/Rust 相同锁 key 字面量）。app.disableCron 为 true 时不执行。
// - apiLogCleanup：每天 02:00（业务时区）清理过期 api 访问/错误日志
// - collectRedisMemory：每 30 分钟采样 Redis 内存快照（对齐 Go sampleRedisMemorySnapshot）
// - collectTableSizes：每 6 小时采集各表大小写入 sys_table_size_snapshot
@Component
class CronJobs(
    private val jdbc: JdbcTemplate,
    private val redis: StringRedisTemplate,
    private val distributedLock: DistributedLock,
    private val appProps: AppProps,
    private val mapper: ObjectMapper,
    // 保留天数（外部配置，对齐 NestJS env 默认 7/30；0 关闭对应清理）
    @Value("\${API_ACCESS_LOG_RETENTION_DAYS:7}") private val accessLogRetentionDays: Long,
    @Value("\${API_ERROR_LOG_RETENTION_DAYS:30}") private val errorLogRetentionDays: Long,
) {
    private val log = LoggerFactory.getLogger(javaClass)

    // ========== API 日志清理 ==========

    // 每天 02:00（业务时区）执行，对齐 NestJS apiLogCleanup
    @Scheduled(cron = "0 0 2 * * *", zone = "\${BIZ_TIMEZONE:Asia/Shanghai}")
    fun apiLogCleanup() {
        if (appProps.disableCron) return
        runCatching {
            distributedLock.withLock(RedisKeys.LOCK_API_LOG_CLEANUP, Duration.ofMinutes(5)) {
                log.debug("[apiLogCleanup] start accessDays={} errorDays={}", accessLogRetentionDays, errorLogRetentionDays)
                if (accessLogRetentionDays > 0) {
                    val deleted = cleanLogBefore("api_access_log", daysAgo(accessLogRetentionDays))
                    log.info("[apiLogCleanup] access deleted={}", deleted)
                }
                if (errorLogRetentionDays > 0) {
                    val deleted = cleanLogBefore("api_error_log", daysAgo(errorLogRetentionDays))
                    log.info("[apiLogCleanup] error deleted={}", deleted)
                }
            }
        }.onFailure { e ->
            e.printStackTrace()
            log.error("[apiLogCleanup] 清理失败", e)
        }
    }

    // 分批删除过期日志：单批 1000 条，循环到无更多。表可能不存在则打印堆栈跳过。
    private fun cleanLogBefore(table: String, cutoff: LocalDateTime): Int {
        var total = 0
        try {
            while (true) {
                val affected = jdbc.update("DELETE FROM `$table` WHERE create_time < ? LIMIT 1000", cutoff)
                total += affected
                if (affected < 1000) break
            }
        } catch (e: Exception) {
            // 表不存在（api log 表由 NestJS infra 维护，共库可能未建）则跳过
            e.printStackTrace()
            log.warn("[apiLogCleanup] 清理 {} 失败（表可能不存在），跳过", table)
        }
        return total
    }

    private fun daysAgo(days: Long): LocalDateTime =
        LocalDateTime.now(ZoneOffset.UTC).minusDays(days)

    // ========== Redis 内存采集 ==========

    // 每 30 分钟，启动延迟 30s（对齐 Go/Rust：30 分钟间隔）
    @Scheduled(fixedRate = 30 * 60 * 1000, initialDelay = 30 * 1000)
    fun collectRedisMemory() {
        if (appProps.disableCron) return
        runCatching {
            distributedLock.withLock(RedisKeys.LOCK_CRON_REDIS_MEMORY, Duration.ofSeconds(120)) {
                sampleRedisMemory()
            }
        }.onFailure { e ->
            e.printStackTrace()
            log.error("[collectRedisMemory] 采集失败", e)
        }
    }

    // 采样 Redis 内存快照并写入 List（对齐 Go sampleRedisMemorySnapshot 结构）
    private fun sampleRedisMemory() {
        val infoMemory = redis.execute(RedisCallback<Properties?> { conn -> conn.serverCommands().info("memory") })
        val dbSize = redis.execute(RedisCallback<Long?> { conn -> conn.serverCommands().dbSize() }) ?: 0L
        val usedMemory = infoMemory?.getProperty("used_memory")?.toLongOrNull() ?: 0L
        val usedMemoryHuman = infoMemory?.getProperty("used_memory_human")?.takeIf { it.isNotBlank() } ?: "0B"

        // SCAN 采样最多 SAMPLE_SIZE 个 key，逐 key MEMORY USAGE / TYPE / TTL
        data class KeyInfo(val key: String, val bytes: Long, val type: String, val ttl: Long)
        val keySizes = ArrayList<KeyInfo>()
        val prefixTotals = LinkedHashMap<String, Pair<Int, Long>>() // prefix -> (count, totalBytes)

        redis.execute(RedisCallback<Unit> { conn ->
            val cursor: Cursor<ByteArray> = conn.keyCommands().scan(
                ScanOptions.scanOptions().match("*").count(200).build(),
            )
            cursor.use {
                while (it.hasNext() && keySizes.size < SAMPLE_SIZE) {
                    val keyBytes = it.next()
                    val key = String(keyBytes)
                    val bytes = memoryUsage(conn, keyBytes)
                    val type = runCatching { conn.keyCommands().type(keyBytes)?.code() ?: "none" }.getOrDefault("none")
                    val ttl = runCatching { conn.keyCommands().ttl(keyBytes) ?: -1L }.getOrDefault(-1L)
                    keySizes.add(KeyInfo(key, bytes, type, ttl))

                    val parts = key.split(":")
                    val prefix = if (parts.size >= 2) "${parts[0]}:${parts[1]}" else parts[0]
                    val (count, totalBytes) = prefixTotals[prefix] ?: (0 to 0L)
                    prefixTotals[prefix] = (count + 1) to (totalBytes + bytes)
                }
            }
            Unit
        })

        val sampledKeys = keySizes.size
        val topKeys = keySizes.sortedByDescending { it.bytes }.take(TOP_N).map {
            linkedMapOf("key" to it.key, "bytes" to it.bytes, "type" to it.type, "ttl" to it.ttl)
        }
        val prefixStats = prefixTotals.entries
            .map { linkedMapOf("prefix" to it.key, "count" to it.value.first, "totalBytes" to it.value.second) }
            .sortedByDescending { it["totalBytes"] as Long }
            .take(TOP_N)

        val snapshot = linkedMapOf<String, Any?>(
            "snapshotAt" to Instant.now().truncatedTo(ChronoUnit.SECONDS).toString(),
            "totalKeys" to dbSize,
            "usedMemory" to usedMemory,
            "usedMemoryHuman" to usedMemoryHuman,
            "sampledKeys" to sampledKeys,
            "topKeys" to topKeys,
            "prefixStats" to prefixStats,
        )

        val json = mapper.writeValueAsString(snapshot)
        redis.opsForList().leftPush(RedisKeys.SYS_MEM_SNAPSHOT, json)
        redis.opsForList().trim(RedisKeys.SYS_MEM_SNAPSHOT, 0, RedisKeys.MEM_SNAPSHOT_MAX - 1)
        log.debug("[collectRedisMemory] sampled={} top1={}", sampledKeys, topKeys.firstOrNull()?.get("key"))
    }

    // MEMORY USAGE <key>：无高层 API，走底层命令；失败返回 0
    private fun memoryUsage(conn: RedisConnection, keyBytes: ByteArray): Long =
        runCatching {
            val result = conn.execute("MEMORY", "USAGE".toByteArray(), keyBytes)
            (result as? Number)?.toLong() ?: 0L
        }.getOrDefault(0L)

    // ========== 表大小采集 ==========

    // 每 6 小时，启动延迟 15s（对齐 Go/Rust）
    @Scheduled(fixedRate = 6 * 60 * 60 * 1000, initialDelay = 15 * 1000)
    fun collectTableSizes() {
        if (appProps.disableCron) return
        runCatching {
            distributedLock.withLock(RedisKeys.LOCK_CRON_TABLE_SIZES, Duration.ofSeconds(120)) {
                sampleTableSizes()
            }
        }.onFailure { e ->
            e.printStackTrace()
            log.error("[collectTableSizes] 采集失败", e)
        }
    }

    // 查 information_schema 各表 rows/data/index，批量写入 sys_table_size_snapshot
    private fun sampleTableSizes() {
        try {
            val rows = jdbc.queryForList(
                """
                SELECT TABLE_NAME as tableName, TABLE_ROWS as tableRows,
                       DATA_LENGTH as dataLength, INDEX_LENGTH as indexLength
                FROM information_schema.TABLES
                WHERE TABLE_SCHEMA = DATABASE()
                """.trimIndent(),
            )
            if (rows.isEmpty()) return
            val now = LocalDateTime.now(ZoneOffset.UTC)
            // 批量 INSERT（单批一条 SQL，表数量远少于 1000）
            val sql = StringBuilder(
                "INSERT INTO sys_table_size_snapshot (snapshot_at, table_name, table_rows, data_size_mb, index_size_mb) VALUES ",
            )
            val args = ArrayList<Any?>()
            rows.forEachIndexed { index, row ->
                if (index > 0) sql.append(", ")
                sql.append("(?, ?, ?, ?, ?)")
                val tableRows = (row["tableRows"] as? Number)?.toLong() ?: 0L
                val dataMb = ((row["dataLength"] as? Number)?.toDouble() ?: 0.0) / 1024.0 / 1024.0
                val indexMb = ((row["indexLength"] as? Number)?.toDouble() ?: 0.0) / 1024.0 / 1024.0
                args.add(now)
                args.add(row["tableName"]?.toString() ?: "")
                args.add(tableRows.toString())
                args.add(String.format("%.2f", dataMb))
                args.add(String.format("%.2f", indexMb))
            }
            jdbc.update(sql.toString(), *args.toTypedArray())

            // 清理旧数据（保留 30 天，对齐 Rust TABLE_SIZE_RETENTION_DAYS）
            jdbc.update(
                "DELETE FROM sys_table_size_snapshot WHERE snapshot_at < ?",
                now.minusDays(TABLE_SIZE_RETENTION_DAYS),
            )
            log.debug("[collectTableSizes] 采集 {} 张表大小", rows.size)
        } catch (e: Exception) {
            // sys_table_size_snapshot 表可能不存在则打印堆栈跳过
            e.printStackTrace()
            log.warn("[collectTableSizes] 写入失败（表可能不存在），跳过", e)
        }
    }

    companion object {
        // Redis 采样上限与 top-N（对齐 Go/Rust：sample 2000，top 50）
        private const val SAMPLE_SIZE = 2000
        private const val TOP_N = 50
        // 表大小快照保留天数
        private const val TABLE_SIZE_RETENTION_DAYS = 30L
    }
}
