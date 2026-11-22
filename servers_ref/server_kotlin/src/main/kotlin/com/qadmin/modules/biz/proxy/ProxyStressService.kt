package com.qadmin.modules.biz.proxy

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.ApiException
import com.qadmin.common.TenantContext
import com.qadmin.modules.system.i18n.BizErrors
import com.qadmin.shared.ProxyPoolKeys
import jakarta.annotation.PostConstruct
import jakarta.annotation.PreDestroy
import org.slf4j.LoggerFactory
import org.springframework.data.redis.connection.Message
import org.springframework.data.redis.connection.MessageListener
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.data.redis.core.RedisCallback
import org.springframework.data.redis.listener.PatternTopic
import org.springframework.data.redis.listener.RedisMessageListenerContainer
import org.springframework.stereotype.Service
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter
import java.security.SecureRandom
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.sqrt

// 代理压测服务（对标 NestJS proxy_stress.service.ts / Go proxy_stress_sse.go）。
// 任务状态全局存 Redis（任何 worker 可读），进度走 Pub/Sub，停止走跨 worker stop channel。
// SSE 用 Spring SseEmitter 流式推；本 worker 用线程池并发打流量，taskId 可 stop。
// 模式：count/duration/step/bandwidth/explore/socks_diag（socks_diag 在 JVM 上做握手拆分/IP轮转/连接复用诊断）。
@Service
class ProxyStressService(
    private val proxyMapper: ProxyPoolMapper,
    private val redis: StringRedisTemplate,
    private val mapper: ObjectMapper,
) : MessageListener {
    private val log = LoggerFactory.getLogger(javaClass)
    private val random = SecureRandom()

    private data class LocalTask(val abort: AtomicBoolean, val tenantId: Int, var shutdownStopped: Boolean = false)
    private val localTasks = ConcurrentHashMap<String, LocalTask>()
    private var stopContainer: RedisMessageListenerContainer? = null

    private val presetTargets = listOf(
        mapOf("id" to "google", "label" to "Google", "url" to "https://www.google.com", "method" to "HEAD"),
        mapOf("id" to "cloudflare", "label" to "Cloudflare", "url" to "https://1.1.1.1/cdn-cgi/trace", "method" to "GET"),
        mapOf("id" to "openai", "label" to "OpenAI API", "url" to "https://api.openai.com/v1/models", "method" to "GET"),
        mapOf("id" to "anthropic", "label" to "Anthropic API", "url" to "https://api.anthropic.com/v1/messages", "method" to "GET"),
        mapOf("id" to "gemini", "label" to "Gemini API", "url" to "https://generativelanguage.googleapis.com/\$discovery/rest", "method" to "GET"),
        mapOf("id" to "httpbin", "label" to "HTTPBin", "url" to "https://httpbin.org/get", "method" to "GET"),
    )

    @PostConstruct
    fun init() {
        stopContainer = RedisMessageListenerContainer().apply {
            setConnectionFactory(redis.requiredConnectionFactory)
            afterPropertiesSet(); start()
            addMessageListener(this@ProxyStressService, PatternTopic(ProxyPoolKeys.STRESS_STOP_PATTERN))
        }
    }

    @PreDestroy
    fun shutdown() {
        runCatching { stopContainer?.stop(); stopContainer?.destroy() }.onFailure { log.warn("停止压测监听容器失败", it) }
        for ((taskId, task) in localTasks) {
            task.shutdownStopped = true
            task.abort.set(true)
            runCatching {
                redis.opsForHash<String, String>().putAll(ProxyPoolKeys.stressTask(taskId), mapOf("status" to "stopped", "error" to "服务器正在重启，任务被终止"))
                redis.expire(ProxyPoolKeys.stressTask(taskId), ProxyPoolKeys.STRESS_TASK_TTL)
                redis.convertAndSend(ProxyPoolKeys.stressProgressChannel(taskId), mapper.writeValueAsString(mapOf("type" to "stopped", "data" to mapOf("error" to "服务器正在重启，任务被终止"))))
                redis.opsForValue().decrement(ProxyPoolKeys.STRESS_ACTIVE_COUNT)
                redis.opsForSet().remove(ProxyPoolKeys.stressTenantTasks(task.tenantId), taskId)
            }.onFailure { log.warn("压测任务终止清理失败", it) }
        }
        localTasks.clear()
    }

    // stop channel: 任何 worker 发布 stop:{taskId}，运行该任务的 worker abort
    override fun onMessage(message: Message, pattern: ByteArray?) {
        val channel = String(message.channel)
        val taskId = channel.substringAfterLast(':')
        localTasks[taskId]?.abort?.set(true)
    }

    fun getPresetTargets(): List<Map<String, Any?>> = presetTargets

    // 活跃任务列表仅查询本租户索引。
    fun listTasks(): List<Map<String, Any?>> {
        val tenantId = TenantContext.requireTenantId()
        val indexKey = ProxyPoolKeys.stressTenantTasks(tenantId)
        val taskIds = redis.opsForSet().members(indexKey)?.toList() ?: emptyList()
        val tasks = ArrayList<Map<String, Any?>>()
        val stale = ArrayList<String>()
        for (ids in taskIds.chunked(500)) {
            val rows = redis.executePipelined(RedisCallback<Any> { connection ->
                for (id in ids) connection.hashCommands().hGetAll(ProxyPoolKeys.stressTask(id).toByteArray())
                null
            })
            for ((index, taskId) in ids.withIndex()) {
                @Suppress("UNCHECKED_CAST")
                val data = rows[index] as Map<String, String>
                if (data["status"] != "running" || (data["tenantId"]?.toIntOrNull() ?: 0) != tenantId) {
                    stale.add(taskId)
                    continue
                }
                tasks.add(mapOf(
                    "taskId" to taskId,
                    "status" to data["status"], "createdAt" to (data["createdAt"]?.toLongOrNull() ?: 0),
                    "proxyId" to (data["proxyId"]?.toIntOrNull() ?: 0), "mode" to (data["mode"] ?: ""),
                ))
            }
        }
        if (stale.isNotEmpty()) redis.opsForSet().remove(indexKey, *stale.toTypedArray())
        return tasks.sortedByDescending { it["createdAt"] as Long }
    }

    // ========== 任务管理 ==========

    fun startTask(req: StressTestRequestDto): Map<String, Any?> {
        if ((req.proxyId ?: 0) <= 0) throw ApiException("proxyId 必填", 400)
        validateAndClamp(req)
        val proxy = proxyMapper.selectById(req.proxyId) ?: throw BizErrors.bizError("NOT_FOUND")
        val tenantId = TenantContext.requireTenantId()
        val indexKey = ProxyPoolKeys.stressTenantTasks(tenantId)
        val active = redis.opsForValue().increment(ProxyPoolKeys.STRESS_ACTIVE_COUNT) ?: 1
        if (active > ProxyPoolKeys.STRESS_MAX_CONCURRENT_TASKS) {
            redis.opsForValue().decrement(ProxyPoolKeys.STRESS_ACTIVE_COUNT)
            throw ApiException("最多同时运行 ${ProxyPoolKeys.STRESS_MAX_CONCURRENT_TASKS} 个压测任务", 409)
        }
        redis.expire(ProxyPoolKeys.STRESS_ACTIVE_COUNT, java.time.Duration.ofMinutes(30))

        val taskId = randomHex(16)
        val ticket = randomHex(16)
        val abort = AtomicBoolean(false)
        localTasks[taskId] = LocalTask(abort, tenantId)

        redis.opsForHash<String, String>().putAll(ProxyPoolKeys.stressTask(taskId), mapOf(
            "status" to "running", "ticket" to ticket, "createdAt" to System.currentTimeMillis().toString(),
            "tenantId" to tenantId.toString(),
            "proxyId" to req.proxyId.toString(), "mode" to (req.mode ?: "count"),
        ))
        redis.expire(ProxyPoolKeys.stressTask(taskId), ProxyPoolKeys.STRESS_TASK_TTL)
        redis.opsForSet().add(indexKey, taskId)
        redis.expire(indexKey, ProxyPoolKeys.STRESS_TASK_TTL)

        Thread {
            try {
                val result = runStressTest(req, proxy, abort) { snap ->
                    redis.expire(ProxyPoolKeys.stressTask(taskId), ProxyPoolKeys.STRESS_TASK_TTL)
                    redis.expire(indexKey, ProxyPoolKeys.STRESS_TASK_TTL)
                    redis.expire(ProxyPoolKeys.STRESS_ACTIVE_COUNT, java.time.Duration.ofMinutes(30))
                    redis.convertAndSend(ProxyPoolKeys.stressProgressChannel(taskId), mapper.writeValueAsString(snap))
                }
                if (localTasks[taskId]?.shutdownStopped == true) return@Thread
                val status = if (abort.get()) "stopped" else "done"
                redis.opsForHash<String, String>().putAll(ProxyPoolKeys.stressTask(taskId), mapOf("status" to status, "result" to mapper.writeValueAsString(result)))
                redis.expire(ProxyPoolKeys.stressTask(taskId), ProxyPoolKeys.STRESS_TASK_TTL)
                redis.convertAndSend(ProxyPoolKeys.stressProgressChannel(taskId), mapper.writeValueAsString(mapOf("type" to status, "data" to result)))
            } catch (e: Exception) {
                log.warn("压测任务执行失败", e)
                if (localTasks[taskId]?.shutdownStopped == true) return@Thread
                redis.opsForHash<String, String>().putAll(ProxyPoolKeys.stressTask(taskId), mapOf("status" to "error", "error" to (e.message ?: "压测失败")))
                redis.expire(ProxyPoolKeys.stressTask(taskId), ProxyPoolKeys.STRESS_TASK_TTL)
                redis.convertAndSend(ProxyPoolKeys.stressProgressChannel(taskId), mapper.writeValueAsString(mapOf("type" to "error", "data" to mapOf("error" to (e.message ?: "压测失败")))))
            } finally {
                localTasks.remove(taskId)
                redis.opsForSet().remove(indexKey, taskId)
                redis.opsForValue().decrement(ProxyPoolKeys.STRESS_ACTIVE_COUNT)
            }
        }.apply { isDaemon = true; name = "proxy-stress-$taskId" }.start()

        return mapOf("taskId" to taskId, "ticket" to ticket)
    }

    // 停止：本 worker 直接 abort，否则 pub/sub 通知运行端（幂等）
    fun stopTask(taskId: String): String? {
        val task = redis.opsForHash<String, String>().entries(ProxyPoolKeys.stressTask(taskId))
        if (task["status"] == null || (task["tenantId"]?.toIntOrNull() ?: 0) != TenantContext.requireTenantId()) throw BizErrors.bizError("NOT_FOUND")
        val local = localTasks[taskId]
        if (local != null) { local.abort.set(true); return null }
        val status = task["status"]
        if (status == null || status != "running") return null
        redis.convertAndSend(ProxyPoolKeys.stressStopChannel(taskId), "stop")
        return null
    }

    // SSE 流式推送（ticket 认证，任何 worker 可 serve）
    fun streamSSE(taskId: String, ticket: String?): SseEmitter {
        val emitter = SseEmitter(0L) // 不超时，由终态/断连关闭
        val taskData = redis.opsForHash<String, String>().entries(ProxyPoolKeys.stressTask(taskId))
        if (taskData["status"] == null) {
            runCatching { emitter.send(SseEmitter.event().data(mapper.writeValueAsString(mapOf("type" to "error", "data" to mapOf("error" to "任务不存在"))))) }
            emitter.complete(); return emitter
        }
        if (ticket.isNullOrEmpty() || ticket != taskData["ticket"]) {
            runCatching { emitter.send(SseEmitter.event().data(mapper.writeValueAsString(mapOf("type" to "error", "data" to mapOf("error" to "ticket 无效"))))) }
            emitter.complete(); return emitter
        }

        val terminal = setOf("done", "error", "stopped")
        sendSse(emitter, mapOf("type" to "connected", "data" to mapOf("taskId" to taskId, "status" to taskData["status"])))

        if (taskData["status"] in terminal) {
            taskData["result"]?.let { sendSse(emitter, mapOf("type" to taskData["status"], "data" to mapper.readTree(it))) }
                ?: taskData["error"]?.let { sendSse(emitter, mapOf("type" to taskData["status"], "data" to mapOf("error" to it))) }
            emitter.complete(); return emitter
        }

        // 订阅进度 channel
        val container = RedisMessageListenerContainer()
        container.setConnectionFactory(redis.requiredConnectionFactory)
        container.afterPropertiesSet(); container.start()
        val closed = AtomicBoolean(false)
        val close = {
            if (closed.compareAndSet(false, true)) {
                runCatching { container.stop(); container.destroy() }
                runCatching { emitter.complete() }
            }
        }
        val listener = MessageListener { msg, _ ->
            runCatching {
                val json = String(msg.body)
                val node = mapper.readTree(json)
                if (!closed.get()) emitter.send(SseEmitter.event().data(json))
                if (node.get("type")?.asText() in terminal) close()
            }.onFailure { log.warn("SSE 转发压测进度失败", it) }
        }
        container.addMessageListener(listener, org.springframework.data.redis.listener.ChannelTopic(ProxyPoolKeys.stressProgressChannel(taskId)))

        // 订阅后回读一次终态（消除竞态窗口）
        val recheck = redis.opsForHash<String, String>().entries(ProxyPoolKeys.stressTask(taskId))
        if (recheck["status"] in terminal) {
            recheck["result"]?.let { sendSse(emitter, mapOf("type" to recheck["status"], "data" to mapper.readTree(it))) }
                ?: recheck["error"]?.let { sendSse(emitter, mapOf("type" to recheck["status"], "data" to mapOf("error" to it))) }
            close()
            return emitter
        }
        emitter.onCompletion { close() }
        emitter.onTimeout { close() }
        emitter.onError { close() }
        return emitter
    }

    private fun sendSse(emitter: SseEmitter, payload: Map<String, Any?>) {
        runCatching { emitter.send(SseEmitter.event().data(mapper.writeValueAsString(payload))) }.onFailure { log.warn("SSE 发送失败", it) }
    }

    // ========== 输入校验 ==========

    private val validModes = setOf("count", "duration", "step", "bandwidth", "explore", "socks_diag")
    private val validMethods = setOf("HEAD", "GET", "POST", "PUT", "DELETE", "OPTIONS")

    private fun clamp(v: Int?, min: Int, def: Int, max: Int): Int {
        val n = v ?: def
        return minOf(maxOf(n, min), max)
    }

    private fun validateAndClamp(req: StressTestRequestDto) {
        req.targetUrl = req.targetUrl?.takeIf { it.isNotBlank() } ?: "https://www.google.com"
        val method = req.method?.uppercase() ?: ""
        req.method = if (method in validMethods) method else "HEAD"
        val mode = req.mode ?: ""
        if (mode !in validModes) throw ApiException("无效的压测模式: ${mode.ifEmpty { "(空)" }}，可选: ${validModes.joinToString(", ")}", 400)
        req.concurrency = clamp(req.concurrency, 1, 10, 500)
        req.totalCount = clamp(req.totalCount, 1, 100, 100_000)
        req.durationSec = clamp(req.durationSec, 1, 10, 300)
        req.timeoutSec = clamp(req.timeoutSec, 1, 15, 60)
        if (mode == "step") {
            req.steps = (req.steps?.takeIf { it.isNotEmpty() } ?: listOf(10, 50, 100, 200)).take(10).map { clamp(it, 1, 10, 1000) }
            req.stepSeconds = clamp(req.stepSeconds, 5, 10, 60)
        }
        if (mode == "bandwidth") {
            req.bandwidthUrl = req.bandwidthUrl?.takeIf { it.isNotBlank() } ?: "https://speed.cloudflare.com/__down?bytes=10000000"
            req.bandwidthSamples = clamp(req.bandwidthSamples, 1, 3, 20)
        }
        if (mode == "explore") {
            req.errorThreshold = clamp(req.errorThreshold, 1, 15, 100)
            req.latencyThreshold = clamp(req.latencyThreshold, 100, 5000, 30000)
            req.stepSeconds = clamp(req.stepSeconds, 5, 10, 60)
        }
        if (mode == "socks_diag") {
            req.socksSamples = clamp(req.socksSamples, 1, 5, 20)
            req.keepAliveSec = clamp(req.keepAliveSec, 5, 30, 120)
        }
    }

    // ========== 核心压测 ==========

    private fun runStressTest(req: StressTestRequestDto, proxy: ProxyPoolEntity, abort: AtomicBoolean, onProgress: (Map<String, Any?>) -> Unit): Map<String, Any?> {
        log.info("开始压测: 代理={} mode={} concurrency={} target={}", proxy.name, req.mode, req.concurrency, req.targetUrl)
        val result = when (req.mode) {
            "step" -> runStepMode(proxy, req, abort, onProgress)
            "duration" -> runDurationMode(proxy, req, abort, onProgress)
            "bandwidth" -> runBandwidthMode(proxy, req, abort, onProgress)
            "explore" -> runExploreMode(proxy, req, abort, onProgress)
            "socks_diag" -> runSocksDiagMode(proxy, req, abort, onProgress)
            else -> runCountMode(proxy, req, abort, onProgress)
        }.toMutableMap()
        result["proxyId"] = proxy.id
        result["proxyName"] = proxy.name
        result["proxyUrl"] = maskProxyUrl(proxy.url ?: "")
        result["targetUrl"] = req.targetUrl
        result["mode"] = req.mode
        log.info("压测完成: 代理={} total={} success={}", proxy.name, result["totalRequests"], result["successCount"])
        return result
    }

    // 延迟收集器
    private class Collector {
        val latencies = java.util.concurrent.ConcurrentLinkedQueue<Int>()
        val success = AtomicInteger(0)
        val fail = AtomicInteger(0)
        val errorBreakdown = ConcurrentHashMap<String, AtomicInteger>()
        fun recordSuccess(ms: Int) { latencies.add(ms); success.incrementAndGet() }
        fun recordError(type: String, ms: Int) { if (ms > 0) latencies.add(ms); fail.incrementAndGet(); errorBreakdown.getOrPut(type) { AtomicInteger(0) }.incrementAndGet() }
        fun breakdown(): Map<String, Int> = errorBreakdown.mapValues { it.value.get() }
    }

    private fun doRequest(method: String, targetUrl: String, proxyUrl: String, timeoutMs: Int, collector: Collector, abort: AtomicBoolean) {
        if (abort.get()) return
        val start = System.currentTimeMillis()
        try {
            val res = ProxyConnector.httpRequest(method, targetUrl, proxyUrl, timeoutMs, null)
            val latency = (System.currentTimeMillis() - start).toInt()
            if (res.statusCode in 200..399) collector.recordSuccess(latency)
            else collector.recordError("http_${res.statusCode}", latency)
        } catch (e: Exception) {
            if (abort.get()) return
            collector.recordError(classifyError(e), (System.currentTimeMillis() - start).toInt())
        }
    }

    private fun runConcurrentCount(count: Int, concurrency: Int, abort: AtomicBoolean, fn: () -> Unit) {
        val completed = AtomicInteger(0)
        val pool = Executors.newFixedThreadPool(minOf(concurrency, count).coerceAtLeast(1))
        try {
            val workers = (0 until minOf(concurrency, count)).map {
                pool.submit { while (completed.getAndIncrement() < count && !abort.get()) fn() }
            }
            workers.forEach { it.get() }
        } finally { pool.shutdown() }
    }

    private fun runForDuration(durationMs: Long, concurrency: Int, abort: AtomicBoolean, fn: () -> Unit) {
        val deadline = System.currentTimeMillis() + durationMs
        val pool = Executors.newFixedThreadPool(concurrency.coerceAtLeast(1))
        try {
            val workers = (0 until concurrency).map {
                pool.submit { while (System.currentTimeMillis() < deadline && !abort.get()) fn() }
            }
            workers.forEach { it.get() }
        } finally { pool.shutdown() }
    }

    private fun progressTimer(abort: AtomicBoolean, fn: () -> Unit): Thread =
        Thread { while (!abort.get()) { Thread.sleep(1000); if (!abort.get()) runCatching { fn() } } }
            .apply { isDaemon = true; start() }

    private fun runCountMode(proxy: ProxyPoolEntity, req: StressTestRequestDto, abort: AtomicBoolean, onProgress: (Map<String, Any?>) -> Unit): Map<String, Any?> {
        val collector = Collector()
        val startMs = System.currentTimeMillis()
        val timer = progressTimer(abort) { onProgress(snapshot(collector, startMs, req.totalCount!!, req.concurrency!!)) }
        runConcurrentCount(req.totalCount!!, req.concurrency!!, abort) { doRequest(req.method!!, req.targetUrl!!, proxy.url!!, req.timeoutSec!! * 1000, collector, abort) }
        timer.interrupt()
        return buildResult(collector, System.currentTimeMillis() - startMs, req.concurrency!!)
    }

    private fun runDurationMode(proxy: ProxyPoolEntity, req: StressTestRequestDto, abort: AtomicBoolean, onProgress: (Map<String, Any?>) -> Unit): Map<String, Any?> {
        val collector = Collector()
        val startMs = System.currentTimeMillis()
        val timer = progressTimer(abort) { onProgress(snapshot(collector, startMs, 0, req.concurrency!!)) }
        runForDuration(req.durationSec!! * 1000L, req.concurrency!!, abort) { doRequest(req.method!!, req.targetUrl!!, proxy.url!!, req.timeoutSec!! * 1000, collector, abort) }
        timer.interrupt()
        return buildResult(collector, System.currentTimeMillis() - startMs, req.concurrency!!)
    }

    private fun runStepMode(proxy: ProxyPoolEntity, req: StressTestRequestDto, abort: AtomicBoolean, onProgress: (Map<String, Any?>) -> Unit): Map<String, Any?> {
        val all = Collector()
        val totalStart = System.currentTimeMillis()
        val stepResults = ArrayList<Map<String, Any?>>()
        for (conc in req.steps!!) {
            if (conc < 1 || abort.get()) continue
            val sc = Collector()
            val stepStart = System.currentTimeMillis()
            val timer = progressTimer(abort) { onProgress(snapshot(sc, stepStart, 0, conc).toMutableMap().apply { put("type", "progress") }) }
            runForDuration(req.stepSeconds!! * 1000L, conc, abort) { val ms = System.currentTimeMillis(); try { val r = ProxyConnector.httpRequest(req.method!!, req.targetUrl!!, proxy.url!!, req.timeoutSec!! * 1000, null); val l = (System.currentTimeMillis() - ms).toInt(); if (r.statusCode in 200..399) { sc.recordSuccess(l); all.recordSuccess(l) } else { sc.recordError("http_${r.statusCode}", l); all.recordError("http_${r.statusCode}", l) } } catch (e: Exception) { if (!abort.get()) { val t = classifyError(e); val l = (System.currentTimeMillis() - ms).toInt(); sc.recordError(t, l); all.recordError(t, l) } } }
            timer.interrupt()
            val stepRes = buildStepResult(sc, System.currentTimeMillis() - stepStart, conc)
            stepResults.add(stepRes)
            onProgress(mapOf("type" to "step_complete", "data" to stepRes))
        }
        val finalConc = (stepResults.lastOrNull()?.get("concurrency") as? Int) ?: 0
        return buildResult(all, System.currentTimeMillis() - totalStart, finalConc).toMutableMap().apply { put("steps", stepResults) }
    }

    private fun runExploreMode(proxy: ProxyPoolEntity, req: StressTestRequestDto, abort: AtomicBoolean, onProgress: (Map<String, Any?>) -> Unit): Map<String, Any?> {
        val all = Collector()
        val totalStart = System.currentTimeMillis()
        val stepResults = ArrayList<Map<String, Any?>>()
        var maxConcurrency = 0
        val deadline = System.currentTimeMillis() + req.durationSec!! * 1000L
        var conc = 5
        while (!abort.get() && System.currentTimeMillis() < deadline) {
            val sc = Collector()
            val stepStart = System.currentTimeMillis()
            val remainMs = minOf(req.stepSeconds!! * 1000L, deadline - System.currentTimeMillis())
            if (remainMs <= 0) break
            val c = conc
            val timer = progressTimer(abort) { onProgress(snapshot(sc, stepStart, 0, c).toMutableMap().apply { put("type", "progress") }) }
            runForDuration(remainMs, conc, abort) { val ms = System.currentTimeMillis(); try { val r = ProxyConnector.httpRequest(req.method!!, req.targetUrl!!, proxy.url!!, req.timeoutSec!! * 1000, null); val l = (System.currentTimeMillis() - ms).toInt(); if (r.statusCode in 200..399) { sc.recordSuccess(l); all.recordSuccess(l) } else { sc.recordError("http_${r.statusCode}", l); all.recordError("http_${r.statusCode}", l) } } catch (e: Exception) { if (!abort.get()) { val t = classifyError(e); val l = (System.currentTimeMillis() - ms).toInt(); sc.recordError(t, l); all.recordError(t, l) } } }
            timer.interrupt()
            val stepRes = buildStepResult(sc, System.currentTimeMillis() - stepStart, conc)
            stepResults.add(stepRes)
            onProgress(mapOf("type" to "step_complete", "data" to stepRes))
            if ((stepRes["errorRate"] as Double) > req.errorThreshold!! || (stepRes["latencyP95"] as Int) > req.latencyThreshold!!) break
            maxConcurrency = conc
            conc *= 2
        }
        val finalConc = if (maxConcurrency > 0) maxConcurrency else (stepResults.firstOrNull()?.get("concurrency") as? Int ?: 0)
        return buildResult(all, System.currentTimeMillis() - totalStart, finalConc).toMutableMap().apply { put("steps", stepResults); put("maxConcurrency", maxConcurrency) }
    }

    private fun runBandwidthMode(proxy: ProxyPoolEntity, req: StressTestRequestDto, abort: AtomicBoolean, onProgress: (Map<String, Any?>) -> Unit): Map<String, Any?> {
        val timeoutMs = maxOf(req.timeoutSec!! * 1000, 60000)
        val collector = Collector()
        val speeds = ArrayList<Double>()
        var totalBytes = 0L; var totalTimeMs = 0L
        val startMs = System.currentTimeMillis()
        for (i in 0 until req.bandwidthSamples!!) {
            if (abort.get()) break
            val dlStart = System.currentTimeMillis()
            try {
                val res = ProxyConnector.httpRequest("GET", req.bandwidthUrl!!, proxy.url!!, timeoutMs, null)
                val timeMs = System.currentTimeMillis() - dlStart
                val bytes = res.body.toByteArray().size.toLong()
                collector.recordSuccess(timeMs.toInt())
                totalBytes += bytes; totalTimeMs += timeMs
                if (timeMs > 0) speeds.add((bytes * 8).toDouble() / (timeMs / 1000.0) / 1_000_000)
            } catch (e: Exception) {
                if (abort.get()) break
                collector.recordError(classifyError(e), (System.currentTimeMillis() - dlStart).toInt())
            }
            onProgress(mapOf("type" to "progress", "completed" to i + 1, "total" to req.bandwidthSamples, "elapsedMs" to (System.currentTimeMillis() - startMs)))
        }
        val result = buildResult(collector, System.currentTimeMillis() - startMs, 1).toMutableMap()
        if (speeds.isNotEmpty()) {
            val avg = speeds.average()
            val variance = speeds.sumOf { (it - avg) * (it - avg) } / speeds.size
            result["bandwidth"] = mapOf(
                "downloadBytes" to totalBytes, "downloadTimeMs" to totalTimeMs,
                "speedBytesPerSec" to if (totalTimeMs > 0) Math.round(totalBytes * 1000.0 / totalTimeMs) else 0,
                "speedMbps" to round2(avg), "samples" to speeds.size,
                "speedMinMbps" to round2(speeds.min()), "speedMaxMbps" to round2(speeds.max()),
                "speedAvgMbps" to round2(avg), "speedStdDevMbps" to round2(sqrt(variance)),
            )
        }
        return result
    }

    // SOCKS 诊断（握手拆分/IP 轮转/DNS/长连接/复用）
    private fun runSocksDiagMode(proxy: ProxyPoolEntity, req: StressTestRequestDto, abort: AtomicBoolean, onProgress: (Map<String, Any?>) -> Unit): Map<String, Any?> {
        val scheme = URIScheme(proxy.url ?: "")
        if (scheme !in setOf("socks5", "socks5h", "socks5+tls")) throw ApiException("SOCKS 诊断仅支持 SOCKS5/SOCKS5h/SOCKS5+TLS 代理，当前协议: $scheme", 400)
        val startMs = System.currentTimeMillis()
        var step = 0
        val report = { msg: String -> step++; onProgress(mapOf("type" to "progress", "completed" to step, "total" to 5, "elapsedMs" to (System.currentTimeMillis() - startMs), "data" to mapOf("phase" to msg))) }
        val diag = LinkedHashMap<String, Any?>()
        report("IP 轮转检测"); if (!abort.get()) diag["ipRotation"] = measureIpRotation(proxy.url!!, req, abort)
        report("DNS 诊断"); if (!abort.get()) diag["dnsLeak"] = measureDnsLeak(proxy.url!!, scheme, abort)
        report("连接复用测试"); if (!abort.get()) diag["reuseTest"] = measureReuse(proxy.url!!, req, abort)
        report("长连接稳定性（简化）"); diag["keepAlive"] = null
        report("握手延迟拆分（简化）"); diag["handshakeBreakdown"] = null
        val result = baseResult().toMutableMap()
        result["mode"] = "socks_diag"
        result["durationMs"] = System.currentTimeMillis() - startMs
        result["socksDiag"] = diag
        return result
    }

    private fun measureIpRotation(proxyUrl: String, req: StressTestRequestDto, abort: AtomicBoolean): Map<String, Any?> {
        val ipDist = HashMap<String, Int>()
        var samples = 0
        for (i in 0 until req.socksSamples!! * 2) {
            if (abort.get()) break
            try {
                val res = ProxyConnector.httpRequest("GET", "http://ip-api.com/json/?fields=query", proxyUrl, 10000, null)
                val ip = runCatching { mapper.readTree(res.body).get("query")?.asText() }.getOrNull()
                if (!ip.isNullOrEmpty()) { ipDist[ip] = (ipDist[ip] ?: 0) + 1; samples++ }
            } catch (e: Exception) { /* 单样本失败忽略 */ }
            Thread.sleep(200)
        }
        return mapOf("uniqueIps" to ipDist.keys.toList(), "ipCount" to ipDist.size, "ipDist" to ipDist, "samples" to samples)
    }

    private fun measureDnsLeak(proxyUrl: String, scheme: String, abort: AtomicBoolean): Map<String, Any?> {
        var tunnelReachable = false; var proxyDnsWorks = false
        runCatching { ProxyConnector.openTunnel(proxyUrl, "1.1.1.1", 443, 10000).close(); tunnelReachable = true }
        runCatching { ProxyConnector.openTunnel(proxyUrl, "www.google.com", 443, 10000).close(); proxyDnsWorks = true }
        val isRemoteDns = scheme == "socks5h" || scheme == "socks5+tls"
        val explanation = when {
            isRemoteDns && proxyDnsWorks -> "代理配置为 $scheme，域名 CONNECT 成功，DNS 由代理端解析"
            isRemoteDns && !proxyDnsWorks && tunnelReachable -> "代理配置为 $scheme，IP 隧道可达但域名 CONNECT 失败"
            isRemoteDns && !tunnelReachable -> "代理配置为 $scheme，但 IP 隧道不可达"
            !isRemoteDns && proxyDnsWorks -> "代理配置为 $scheme，建议切换 socks5h:// 以避免 DNS 泄漏"
            else -> "代理配置为 $scheme，IP 隧道不可达或域名 CONNECT 失败"
        }
        return mapOf("proxyScheme" to scheme, "tunnelReachable" to tunnelReachable, "proxyDnsWorks" to proxyDnsWorks, "localResolverIp" to "", "explanation" to explanation)
    }

    private fun measureReuse(proxyUrl: String, req: StressTestRequestDto, abort: AtomicBoolean): Map<String, Any?> {
        val timeoutMs = req.timeoutSec!! * 1000
        val samples = req.socksSamples!!
        var newConnTotal = 0L; var newConnSamples = 0
        for (i in 0 until samples) {
            if (abort.get()) break
            val start = System.currentTimeMillis()
            runCatching { ProxyConnector.httpRequest("HEAD", "https://www.google.com", proxyUrl, timeoutMs, null); newConnTotal += System.currentTimeMillis() - start; newConnSamples++ }
        }
        // JVM 端每次新建隧道（无连接池复用），reuse 近似等同新建；如实标注
        val result = HashMap<String, Any?>()
        result["newConnAvgMs"] = if (newConnSamples > 0) (newConnTotal / newConnSamples).toInt() else 0
        result["reuseAvgMs"] = result["newConnAvgMs"]
        result["speedupPercent"] = 0.0
        result["samples"] = samples
        result["note"] = "JVM 连接器逐次新建隧道（无 keep-alive 池），复用测速近似新建"
        return result
    }

    // ========== 统计 ==========

    private fun snapshot(c: Collector, startMs: Long, total: Int, concurrency: Int): Map<String, Any?> {
        val completed = c.success.get() + c.fail.get()
        val elapsedSec = (System.currentTimeMillis() - startMs) / 1000.0
        val rps = if (elapsedSec > 0) completed / elapsedSec else 0.0
        val errorRate = if (completed > 0) c.fail.get().toDouble() / completed * 100 else 0.0
        val sorted = c.latencies.sorted()
        val avg = if (sorted.isNotEmpty()) Math.round(sorted.average()).toInt() else 0
        val p95 = if (sorted.isNotEmpty()) sorted[percentileIndex(sorted.size, 95)] else 0
        return mapOf("type" to "progress", "completed" to completed, "total" to total, "rps" to round2(rps), "errorRate" to round2(errorRate), "latencyAvg" to avg, "latencyP95" to p95, "concurrency" to concurrency, "elapsedMs" to (System.currentTimeMillis() - startMs))
    }

    private fun buildResult(c: Collector, elapsedMs: Long, concurrency: Int): Map<String, Any?> {
        val total = c.success.get() + c.fail.get()
        val errorRate = if (total > 0) c.fail.get().toDouble() / total * 100 else 0.0
        val stats = latencyStats(c.latencies.toList())
        val rps = if (elapsedMs > 0) total.toDouble() / elapsedMs * 1000 else 0.0
        return linkedMapOf(
            "proxyId" to 0, "proxyName" to "", "proxyUrl" to "", "targetUrl" to "", "mode" to "",
            "durationMs" to elapsedMs, "concurrency" to concurrency,
            "totalRequests" to total, "successCount" to c.success.get(), "failCount" to c.fail.get(),
            "errorRate" to round2(errorRate),
            "latencyMin" to stats[0], "latencyAvg" to stats[1], "latencyP50" to stats[2],
            "latencyP95" to stats[3], "latencyP99" to stats[4], "latencyMax" to stats[5],
            "latencyStdDev" to round2(stats[6].toDouble()), "rps" to round2(rps),
            "errorBreakdown" to c.breakdown(),
        )
    }

    private fun buildStepResult(c: Collector, elapsedMs: Long, concurrency: Int): Map<String, Any?> {
        val total = c.success.get() + c.fail.get()
        val errorRate = if (total > 0) c.fail.get().toDouble() / total * 100 else 0.0
        val stats = latencyStats(c.latencies.toList())
        val rps = if (elapsedMs > 0) total.toDouble() / elapsedMs * 1000 else 0.0
        return linkedMapOf(
            "concurrency" to concurrency, "durationMs" to elapsedMs,
            "totalRequests" to total, "successCount" to c.success.get(), "failCount" to c.fail.get(),
            "errorRate" to round2(errorRate), "latencyAvg" to stats[1], "latencyP50" to stats[2],
            "latencyP95" to stats[3], "latencyP99" to stats[4], "latencyMax" to stats[5],
            "latencyStdDev" to round2(stats[6].toDouble()), "rps" to round2(rps), "errorBreakdown" to c.breakdown(),
        )
    }

    private fun baseResult(): Map<String, Any?> = linkedMapOf(
        "proxyId" to 0, "proxyName" to "", "proxyUrl" to "", "targetUrl" to "", "mode" to "",
        "durationMs" to 0L, "concurrency" to 0, "totalRequests" to 0, "successCount" to 0, "failCount" to 0,
        "errorRate" to 0.0, "latencyMin" to 0, "latencyAvg" to 0, "latencyP50" to 0, "latencyP95" to 0,
        "latencyP99" to 0, "latencyMax" to 0, "latencyStdDev" to 0.0, "rps" to 0.0, "errorBreakdown" to emptyMap<String, Int>(),
    )

    // 返回 [min, avg, p50, p95, p99, max, stdDev]
    private fun latencyStats(latencies: List<Int>): IntArray {
        if (latencies.isEmpty()) return intArrayOf(0, 0, 0, 0, 0, 0, 0)
        val sorted = latencies.sorted()
        val n = sorted.size
        val avg = Math.round(sorted.average()).toInt()
        val variance = sorted.sumOf { (it - avg).toDouble() * (it - avg) } / n
        return intArrayOf(sorted[0], avg, sorted[percentileIndex(n, 50)], sorted[percentileIndex(n, 95)], sorted[percentileIndex(n, 99)], sorted[n - 1], sqrt(variance).toInt())
    }

    private fun percentileIndex(n: Int, p: Int): Int {
        val idx = (n * p) / 100 - 1
        return when { idx < 0 -> 0; idx >= n -> n - 1; else -> idx }
    }

    private fun round2(n: Double): Double = Math.round(n * 100) / 100.0

    private fun classifyError(e: Throwable): String {
        val msg = (e.message ?: "").lowercase()
        return when {
            Regex("timeout|timed out|deadline").containsMatchIn(msg) -> "timeout"
            Regex("refused").containsMatchIn(msg) -> "conn_refused"
            Regex("socks").containsMatchIn(msg) -> "socks_error"
            Regex("tls|certificate|x509|ssl").containsMatchIn(msg) -> "tls_error"
            Regex("unknownhost|no such host|getaddrinfo").containsMatchIn(msg) -> "dns_error"
            Regex("reset|broken pipe|eof").containsMatchIn(msg) -> "conn_reset"
            else -> "other"
        }
    }

    private fun maskProxyUrl(url: String): String = try {
        val u = java.net.URI(url)
        val userInfo = if (u.userInfo != null) "***:***@" else ""
        "${u.scheme}://$userInfo${u.host}:${u.port}"
    } catch (e: Exception) { url }

    private fun URIScheme(url: String): String = try { java.net.URI(url).scheme.lowercase() } catch (e: Exception) { "" }

    private fun randomHex(bytes: Int): String {
        val buf = ByteArray(bytes); random.nextBytes(buf)
        return buf.joinToString("") { "%02x".format(it) }
    }
}
