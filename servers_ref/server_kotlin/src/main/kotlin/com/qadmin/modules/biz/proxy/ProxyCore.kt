package com.qadmin.modules.biz.proxy

import com.fasterxml.jackson.databind.JsonNode
import com.fasterxml.jackson.databind.ObjectMapper
import com.fasterxml.jackson.databind.node.ObjectNode

// 代理池核心 —— 纯数据结构 + 纯函数（无 Spring 依赖），逐字对齐 NestJS proxy_pool_core.ts / Go core。
// 运行态序列化格式是跨后端契约（与 NestJS/Go/Rust 共享同一 Redis Hash field），字段缩写不可改。
// Kotlin 基座无数据面转发，本核心仅服务：健康探测 recordResult 写运行态 + context-stats 聚合读 + 权重计算。
// 故 AliasTable / 路由选择（sampleProxy/getProxy）未移植（无管理端点消费）。

// ========== 传输层配置默认值（对齐 DEFAULT_TRANSPORT_CONFIG）==========
object ProxyTransportDefaults {
    val DEFAULTS: Map<String, Any?> = linkedMapOf(
        "tcpNoDelay" to true,
        "tcpKeepAlive" to true,
        "tcpKeepAliveInitialDelay" to 30_000,
        "connections" to 240,
        "pipelining" to 1,
        "allowH2" to false,
        "keepAliveTimeout" to 90_000,
        "keepAliveMaxTimeout" to 600_000,
        "headersTimeout" to 120_000,
        "bodyTimeout" to 600_000,
        "socksTimeout" to 10_000,
        "maxCachedSessions" to 100,
        "tlsFingerprintProfileId" to 0,
        "socksTlsVerify" to false,
    )

    // 三级配置合并: global ← group ← proxy，null/undefined 字段跳过（对齐 resolveTransportConfig）
    fun resolve(global: Map<String, Any?>?, group: Map<String, Any?>?, proxy: Map<String, Any?>?): Map<String, Any?> {
        val result = LinkedHashMap<String, Any?>(DEFAULTS)
        for (m in listOf(global, group, proxy)) {
            if (m == null) continue
            for ((k, v) in m) if (v != null) result[k] = v
        }
        return result
    }
}

// 熔断器状态
enum class CircuitState(val code: String) {
    CLOSED("closed"), OPEN("open"), HALF_OPEN("half_open");

    companion object {
        fun from(s: String?): CircuitState = entries.firstOrNull { it.code == s } ?: CLOSED
    }
}

// ========== 熔断器（对齐 CircuitBreaker）==========
class CircuitBreaker {
    var state: CircuitState = CircuitState.CLOSED
    var failureCount = 0
    var lastFailureTime = 0L
    var openedAt = 0L
    var probeInFlight = false

    private val failureThreshold = 5
    private val failureWindowMs = 10_000L
    private val cooldownMs = 30_000L

    fun recordSuccess() {
        if (state == CircuitState.HALF_OPEN) {
            state = CircuitState.CLOSED
            probeInFlight = false
        }
        failureCount = 0
    }

    fun recordFailure() {
        val now = System.currentTimeMillis()
        if (now - lastFailureTime > failureWindowMs) failureCount = 0
        failureCount++
        lastFailureTime = now
        if (state == CircuitState.HALF_OPEN) {
            state = CircuitState.OPEN
            openedAt = now
            probeInFlight = false
            return
        }
        if (state == CircuitState.CLOSED && failureCount >= failureThreshold) {
            state = CircuitState.OPEN
            openedAt = now
        }
    }

    fun checkHalfOpen(): Boolean {
        if (state == CircuitState.OPEN && System.currentTimeMillis() - openedAt >= cooldownMs) {
            state = CircuitState.HALF_OPEN
            probeInFlight = false
            return true
        }
        return false
    }
}

// ========== 慢启动（对齐 SlowStart）==========
class SlowStart {
    var startTime = 0L
    var active = false
    private val durationMs = 60_000.0
    private val minFactor = 0.1

    fun start() {
        startTime = System.currentTimeMillis()
        active = true
    }

    fun getFactor(): Double {
        if (!active) return 1.0
        val elapsed = (System.currentTimeMillis() - startTime).toDouble()
        if (elapsed >= durationMs) {
            active = false
            return 1.0
        }
        return minFactor + (1.0 - minFactor) * (elapsed / durationMs)
    }

    fun isActive(): Boolean = active
}

// ========== 滑动窗口（对齐 SlidingWindow）==========
class WindowBucket(var requests: Int = 0, var successes: Int = 0, var totalLatency: Long = 0, var maxLatency: Int = 0, var timestamp: Long = 0)

class SlidingWindow(windowDurationMs: Long, val bucketCount: Int = 60) {
    val buckets: Array<WindowBucket> = Array(bucketCount) { WindowBucket() }
    val bucketDurationMs: Long = windowDurationMs / bucketCount

    private fun currentBucket(): WindowBucket {
        val now = System.currentTimeMillis()
        val bucketTime = (now / bucketDurationMs) * bucketDurationMs
        val idx = ((now / bucketDurationMs) % bucketCount).toInt()
        if (buckets[idx].timestamp != bucketTime) {
            buckets[idx] = WindowBucket(timestamp = bucketTime)
        }
        return buckets[idx]
    }

    fun record(success: Boolean, latencyMs: Int) {
        val b = currentBucket()
        b.requests++
        if (success) b.successes++
        b.totalLatency += latencyMs
        if (latencyMs > b.maxLatency) b.maxLatency = latencyMs
    }

    data class Stats(val requests: Int, val successes: Int, val avgLatency: Int, val p99Latency: Int, val successRate: Double)

    fun getStats(): Stats {
        val now = System.currentTimeMillis()
        val windowStart = now - bucketCount * bucketDurationMs
        var requests = 0
        var successes = 0
        var totalLatency = 0L
        var maxLatency = 0
        for (b in buckets) {
            if (b.timestamp >= windowStart && b.requests > 0) {
                requests += b.requests
                successes += b.successes
                totalLatency += b.totalLatency
                if (b.maxLatency > maxLatency) maxLatency = b.maxLatency
            }
        }
        return Stats(
            requests, successes,
            if (requests > 0) Math.round(totalLatency.toDouble() / requests).toInt() else 0,
            maxLatency,
            if (requests > 0) successes.toDouble() / requests else 1.0,
        )
    }
}

// ========== 运行态（per proxyId:contextKey）对齐 ProxyRuntimeState ==========
class ProxyRuntimeState(val proxyId: Int, val contextKey: String) {
    var window1m = SlidingWindow(60_000)
    var window5m = SlidingWindow(300_000)
    var window15m = SlidingWindow(900_000)
    var circuitBreaker = CircuitBreaker()
    var slowStart = SlowStart()
    var weight = 0
    var lastActive = 0L

    fun record(transportOk: Boolean, latencyMs: Int, errorType: String?) {
        lastActive = System.currentTimeMillis()
        if (!transportOk && errorType == "goaway") {
            if (circuitBreaker.state == CircuitState.HALF_OPEN) circuitBreaker.probeInFlight = false
            return
        }
        window1m.record(transportOk, latencyMs)
        window5m.record(transportOk, latencyMs)
        window15m.record(transportOk, latencyMs)
        if (transportOk) circuitBreaker.recordSuccess() else circuitBreaker.recordFailure()
    }

    // 序列化为跨后端契约 JSON（字段缩写与 NestJS serialize() 逐字一致）
    fun serialize(mapper: ObjectMapper): String {
        fun winNode(w: SlidingWindow): ObjectNode {
            val arr = mapper.createArrayNode()
            for (b in w.buckets) {
                val bn = mapper.createObjectNode()
                bn.put("r", b.requests); bn.put("s", b.successes); bn.put("tl", b.totalLatency)
                bn.put("ml", b.maxLatency); bn.put("ts", b.timestamp)
                arr.add(bn)
            }
            val o = mapper.createObjectNode()
            o.set<JsonNode>("b", arr); o.put("bd", w.bucketDurationMs)
            return o
        }
        val root = mapper.createObjectNode()
        root.set<JsonNode>("w1", winNode(window1m))
        root.set<JsonNode>("w5", winNode(window5m))
        root.set<JsonNode>("w15", winNode(window15m))
        val cb = mapper.createObjectNode()
        cb.put("state", circuitBreaker.state.code); cb.put("fc", circuitBreaker.failureCount)
        cb.put("lft", circuitBreaker.lastFailureTime); cb.put("oat", circuitBreaker.openedAt)
        cb.put("pif", circuitBreaker.probeInFlight)
        root.set<JsonNode>("cb", cb)
        val ss = mapper.createObjectNode()
        ss.put("st", slowStart.startTime); ss.put("a", slowStart.active)
        root.set<JsonNode>("ss", ss)
        root.put("wt", weight)
        root.put("la", lastActive)
        return mapper.writeValueAsString(root)
    }

    companion object {
        fun deserialize(proxyId: Int, contextKey: String, json: String, mapper: ObjectMapper): ProxyRuntimeState {
            val n = mapper.readTree(json)
            val s = ProxyRuntimeState(proxyId, contextKey)
            s.window1m = deserWin(n.get("w1"), 60_000)
            s.window5m = deserWin(n.get("w5"), 300_000)
            s.window15m = deserWin(n.get("w15"), 900_000)
            n.get("cb")?.let { cb ->
                s.circuitBreaker.state = CircuitState.from(cb.get("state")?.asText())
                s.circuitBreaker.failureCount = cb.get("fc")?.asInt() ?: 0
                s.circuitBreaker.lastFailureTime = cb.get("lft")?.asLong() ?: 0
                s.circuitBreaker.openedAt = cb.get("oat")?.asLong() ?: 0
                s.circuitBreaker.probeInFlight = cb.get("pif")?.asBoolean() ?: false
            }
            n.get("ss")?.let { ss ->
                s.slowStart.startTime = ss.get("st")?.asLong() ?: 0
                s.slowStart.active = ss.get("a")?.asBoolean() ?: false
            }
            s.weight = n.get("wt")?.asInt() ?: 0
            s.lastActive = n.get("la")?.asLong() ?: 0
            return s
        }

        private fun deserWin(node: JsonNode?, windowDurationMs: Long): SlidingWindow {
            val arr = node?.get("b")
            val count = arr?.size() ?: 60
            val sw = SlidingWindow(windowDurationMs, count)
            if (arr != null) {
                for (i in 0 until count) {
                    val d = arr.get(i)
                    sw.buckets[i] = WindowBucket(
                        d.get("r")?.asInt() ?: 0, d.get("s")?.asInt() ?: 0,
                        d.get("tl")?.asLong() ?: 0, d.get("ml")?.asInt() ?: 0, d.get("ts")?.asLong() ?: 0,
                    )
                }
            }
            return sw
        }
    }
}

// ========== 动态权重（对齐 computeDynamicWeight 等纯函数）==========
object ProxyWeight {
    fun healthFactor(rate: Double): Double = when {
        rate >= 0.99 -> 1.0; rate >= 0.95 -> 0.8; rate >= 0.90 -> 0.7
        rate >= 0.80 -> 0.5; rate >= 0.50 -> 0.3; else -> 0.0
    }

    fun latencyFactor(p99: Int): Double = when {
        p99 <= 0 -> 1.0; p99 <= 200 -> 1.0; p99 <= 500 -> 0.8
        p99 <= 1000 -> 0.6; p99 <= 3000 -> 0.3; else -> 0.1
    }

    fun successRateFactor(rate: Double): Double = when {
        rate >= 0.99 -> 1.0; rate >= 0.95 -> 0.8; rate >= 0.90 -> 0.6
        rate >= 0.80 -> 0.5; else -> 0.3
    }

    fun compute(baseWeight: Int, state: ProxyRuntimeState): Int {
        if (state.circuitBreaker.state == CircuitState.OPEN) {
            state.circuitBreaker.checkHalfOpen()
            if (state.circuitBreaker.state == CircuitState.OPEN) return 0
        }
        if (state.circuitBreaker.state == CircuitState.HALF_OPEN) {
            return if (state.circuitBreaker.probeInFlight) 0 else 1
        }
        val s1 = state.window1m.getStats()
        val s5 = state.window5m.getStats()
        if (s5.requests == 0 && s1.requests == 0) {
            return Math.round(baseWeight * state.slowStart.getFactor()).toInt()
        }
        val hf = if (s1.requests > 0) healthFactor(s1.successRate) else 1.0
        val lf = if (s1.requests > 0) latencyFactor(s1.p99Latency) else 1.0
        val sf = if (s5.requests > 0) successRateFactor(s5.successRate) else 1.0
        val ssf = state.slowStart.getFactor()
        val w = Math.round(baseWeight * hf * lf * sf * ssf).toInt()
        return w.coerceIn(0, 100)
    }
}

// ========== 错误分类（对齐 classifyProxyError / FromStatus）==========
object ProxyErrorClassify {
    private val CONTEXT_KEY_RE = Regex("^[a-z0-9_]{1,30}$")
    fun validateContextKey(key: String): Boolean = CONTEXT_KEY_RE.matches(key)

    fun fromStatus(statusCode: Int?): String {
        if (statusCode == null || statusCode == 0) return "connect"
        if (statusCode == 429) return "429"
        if (statusCode >= 500) return "5xx"
        if (statusCode == 408 || statusCode == 504) return "timeout"
        return "other"
    }

    fun fromError(statusCode: Int?, error: Throwable?): String {
        if (statusCode != null && statusCode != 0) return fromStatus(statusCode)
        if (error == null) return "connect"
        val msg = (error.message ?: "").lowercase()
        if (msg.contains("timeout") || msg.contains("timed out")) return "timeout"
        if (msg.contains("refused") || msg.contains("reset") || msg.contains("unknownhost") || msg.contains("connect")) return "connect"
        return "other"
    }

    // 业务流量：收到任何 HTTP 状态码即传输成功；健康探测 successIsTransport 直接用 success
    fun isTransportOk(success: Boolean, statusCode: Int?): Boolean = success || statusCode != null
}

// 请求日志 ring buffer 条目（短字段名，对齐 NestJS ProxyRequestLogEntry）。t=毫秒时间戳, pid=proxy_id,
// ctx=context_key, ok=1成功/0失败, ms=latency_ms, et=error_type（ok 时落库写 "ok"）。
data class ProxyRequestLogEntry(val t: Long, val pid: Int, val ctx: String, val ok: Int, val ms: Int, val et: String, val tid: Int)

// 切换日志 buffer 条目（对齐 NestJS ProxySwitchLogEntry，行字段逐字对齐 biz_proxy_switch_log）。
// eventTime 为 CH DateTime64(3) 墙钟字符串(yyyy-MM-dd HH:mm:ss.SSS, UTC)。
data class ProxySwitchLogEntry(
    val eventTime: String, val proxyIdFrom: Int, val proxyIdTo: Int, val contextKey: String,
    val switchSource: String, val channelId: Int, val channelKeyId: Int, val reason: String, val detail: String, val tenantId: Int,
)
