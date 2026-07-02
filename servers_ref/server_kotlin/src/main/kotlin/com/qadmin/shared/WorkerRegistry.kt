package com.qadmin.shared

import com.fasterxml.jackson.databind.ObjectMapper
import jakarta.annotation.PostConstruct
import jakarta.annotation.PreDestroy
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.scheduling.annotation.Scheduled
import org.springframework.stereotype.Component
import java.net.InetAddress

// Worker 注册（goal 核心）：与 Go/Rust 共用 qadmin:workers，启动注册、10s 心跳+快照、优雅注销、僵尸清理。
// workerId = kotlin_<hostname>_<pid>（带 hostname 防碰撞，对齐 Rust 风格）。
@Component
class WorkerRegistry(
    private val redis: StringRedisTemplate,
    private val metrics: WorkerMetrics,
    private val mapper: ObjectMapper,
) {
    private val log = LoggerFactory.getLogger(javaClass)

    private val hostname: String = System.getenv("HOSTNAME")
        ?: System.getenv("COMPUTERNAME")
        ?: runCatching { InetAddress.getLocalHost().hostName }.getOrNull()
        ?: "unknown"
    private val pid: Long = ProcessHandle.current().pid()
    val workerId: String = "kotlin_${hostname}_$pid"
    private val startedAt: String = metrics.nowRfc3339()

    @PostConstruct
    fun register() {
        runCatching {
            redis.opsForHash<String, String>().put(RedisKeys.WORKERS, workerId, infoJson())
            redis.opsForValue().set(RedisKeys.workerHeartbeat(workerId), "1", RedisKeys.TTL_HEARTBEAT)
            recordSample()
            log.info("Worker 注册完成 workerId={}", workerId)
        }.onFailure { log.error("Worker 注册失败 workerId=$workerId", it) }
    }

    @PreDestroy
    fun deregister() {
        runCatching {
            redis.opsForHash<String, String>().delete(RedisKeys.WORKERS, workerId)
            redis.delete(RedisKeys.workerHeartbeat(workerId))
            redis.delete(RedisKeys.workerSnapshot(workerId, "trends"))
            redis.delete(RedisKeys.workerSnapshot(workerId, "process"))
            redis.delete(RedisKeys.workerSnapshot(workerId, "slots"))
            log.info("Worker 注销完成 workerId={}", workerId)
        }.onFailure { log.error("Worker 注销失败 workerId=$workerId", it) }
    }

    // 心跳 + 快照（10s），对齐 Go startWorkerSampler
    @Scheduled(fixedRate = 10_000)
    fun heartbeatAndSample() {
        runCatching {
            redis.opsForValue().set(RedisKeys.workerHeartbeat(workerId), "1", RedisKeys.TTL_HEARTBEAT)
            redis.opsForHash<String, String>().put(RedisKeys.WORKERS, workerId, infoJson())
            recordSample()
        }.onFailure { log.error("Worker 心跳/采样失败 workerId=$workerId", it) }
    }

    // 僵尸清理（120s）：心跳过期的 worker 从 hash 与快照中移除
    @Scheduled(fixedDelay = 120_000, initialDelay = 120_000)
    fun cleanupZombies() {
        runCatching {
            val all = redis.opsForHash<String, String>().entries(RedisKeys.WORKERS)
            for ((wid, _) in all) {
                if (redis.hasKey(RedisKeys.workerHeartbeat(wid)) != true) removeWorker(wid)
            }
        }.onFailure { log.error("Worker 僵尸清理失败", it) }
    }

    private fun recordSample() {
        val trends = metrics.recordTrendSample()
        val snap = metrics.metricSnapshot()
        val process = LinkedHashMap<String, Any?>(snap).apply {
            put("requests", 0)
            put("nativeContexts", 0)
            put("redis", emptyMap<String, Any>())
            put(
                "mysqlServer",
                mapOf(
                    "threadsConnected" to 0, "threadsRunning" to 0, "questions" to 0, "slowQueries" to 0,
                    "innodbRowLockWaits" to 0, "innodbRowLockTimeAvg" to 0, "abortedConnects" to 0, "abortedClients" to 0,
                ),
            )
        }
        redis.opsForValue().set(RedisKeys.workerSnapshot(workerId, "trends"), mapper.writeValueAsString(trends), RedisKeys.TTL_SNAPSHOT)
        redis.opsForValue().set(RedisKeys.workerSnapshot(workerId, "process"), mapper.writeValueAsString(process), RedisKeys.TTL_SNAPSHOT)
    }

    private fun infoJson(): String = mapper.writeValueAsString(
        linkedMapOf(
            "lang" to "kotlin",
            "pid" to pid,
            "hostname" to hostname,
            "startedAt" to startedAt,
            "lastHeartbeat" to metrics.nowRfc3339(),
        ),
    )

    private fun removeWorker(wid: String) {
        redis.opsForHash<String, String>().delete(RedisKeys.WORKERS, wid)
        redis.delete(RedisKeys.workerHeartbeat(wid))
        redis.delete(RedisKeys.workerSnapshot(wid, "trends"))
        redis.delete(RedisKeys.workerSnapshot(wid, "process"))
        redis.delete(RedisKeys.workerSnapshot(wid, "slots"))
    }

    // ========== 查询（供 monitor/worker 控制器） ==========

    // 所有在线 worker；心跳过期者惰性清理（对齐 Go GetAllWorkers）
    fun getAllWorkers(): List<Map<String, Any?>> {
        val all = redis.opsForHash<String, String>().entries(RedisKeys.WORKERS)
        val result = ArrayList<Map<String, Any?>>(all.size)
        for ((wid, infoJson) in all) {
            if (redis.hasKey(RedisKeys.workerHeartbeat(wid)) != true) {
                removeWorker(wid)
                continue
            }
            val info = runCatching { mapper.readValue(infoJson, Map::class.java) }.getOrNull() ?: continue
            result.add(
                linkedMapOf(
                    "id" to wid,
                    "lang" to info["lang"],
                    "pid" to (info["pid"] as? Number)?.toInt(),
                    "hostname" to info["hostname"],
                    "startedAt" to info["startedAt"],
                    "lastHeartbeat" to info["lastHeartbeat"],
                    "isOnline" to true,
                ),
            )
        }
        return result
    }

    fun getWorkerList(): List<Map<String, Any?>> = getAllWorkers()

    // 聚合所有 worker 的进程指标 + slots（对齐 Go GetAllWorkerMetrics）
    fun getAllWorkerMetrics(): Map<String, Any?> {
        val workerList = getAllWorkers()
        val metricsMap = LinkedHashMap<String, Any?>()
        val slotsMap = LinkedHashMap<String, Any?>()
        metricsMap[workerId] = metrics.metricSnapshot()

        for (w in workerList) {
            val wid = w["id"] as String
            if (wid != workerId) {
                redis.opsForValue().get(RedisKeys.workerSnapshot(wid, "process"))?.let { raw ->
                    runCatching { metricsMap[wid] = mapper.readValue(raw, Map::class.java) }
                }
                redis.opsForValue().get(RedisKeys.workerSnapshot(wid, "slots"))?.let { raw ->
                    runCatching { slotsMap[wid] = mapper.readValue(raw, Map::class.java) }
                }
            }
            // 缺 slots 的 worker 填默认值（对齐三端聚合口径）
            slotsMap.putIfAbsent(wid, mapOf("totalConcurrent" to 0, "totalWaiting" to 0))
        }

        val workers = workerList.map {
            val wid = it["id"] as String
            mapOf(
                "id" to wid, "lang" to it["lang"], "pid" to it["pid"],
                "hostname" to it["hostname"], "startedAt" to it["startedAt"],
                "hasMetrics" to metricsMap.containsKey(wid), "hasSlots" to slotsMap.containsKey(wid),
            )
        }
        return linkedMapOf("workers" to workers, "metrics" to metricsMap, "slots" to slotsMap)
    }

    // 趋势：本地从内存，远端从 Redis snapshot:trends（对齐 Go GetWorkerTrends）
    fun getWorkerTrends(workerId: String?): Map<String, Any?> {
        val result = LinkedHashMap<String, Any?>()
        val target = workerId?.takeIf { it.isNotBlank() } ?: "all"
        if (target == "all" || target == this.workerId) {
            result[this.workerId] = metrics.trendsSnapshot()
        }
        if (target == "all") {
            for (w in getAllWorkers()) {
                val wid = w["id"] as String
                if (wid == this.workerId) continue
                redis.opsForValue().get(RedisKeys.workerSnapshot(wid, "trends"))?.let { raw ->
                    runCatching { result[wid] = mapper.readValue(raw, Map::class.java) }
                }
            }
        } else if (target != this.workerId) {
            redis.opsForValue().get(RedisKeys.workerSnapshot(target, "trends"))?.let { raw ->
                runCatching { result[target] = mapper.readValue(raw, Map::class.java) }
            }
        }
        return result
    }
}
