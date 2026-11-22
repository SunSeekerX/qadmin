package com.qadmin.modules.biz.proxy

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.ApiException
import com.qadmin.common.TenantContext
import com.qadmin.modules.system.i18n.BizErrors
import com.qadmin.shared.DistributedLock
import com.qadmin.shared.ProxyPoolKeys
import jakarta.annotation.PostConstruct
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.scheduling.annotation.Scheduled
import org.springframework.stereotype.Service
import java.net.URI
import java.time.Duration
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicInteger

// 代理健康检查服务（对标 NestJS proxy_health.service.ts）。
// 走代理探测目标 URL 测延迟/可达；健康历史写 Redis List；定时 leader 抢锁全量检查；质量检测多上游打分。
@Service
class ProxyHealthService(
    private val proxyPoolService: ProxyPoolService,
    private val tlsService: TlsFingerprintService,
    private val configMapper: ProxyConfigMapper,
    private val redis: StringRedisTemplate,
    private val distributedLock: DistributedLock,
    private val mapper: ObjectMapper,
) {
    private val log = LoggerFactory.getLogger(javaClass)
    private val healthCheckUrl = "https://www.google.com"
    private val healthCheckTimeout = 10_000
    private val concurrency = 10

    @Volatile private var tenantCronEnabled: Map<Int, Boolean> = emptyMap()
    private val healthConfigKey = "health_check"

    @PostConstruct
    fun init() {
        runCatching {
            reloadConfig()
            proxyPoolService.onConfigChanged { runCatching { reloadConfig() }.onFailure { log.error("重载健康检查配置失败", it) } }
        }.onFailure { log.error("健康检查服务初始化失败", it) }
    }

    // ========== 配置 ==========

    fun getConfig(): Map<String, Any?> = mapOf("cronEnabled" to (tenantCronEnabled[TenantContext.requireTenantId()] ?: true))

    fun updateConfig(dto: UpdateHealthCheckConfigDto): Map<String, Any?> {
        val tenantId = TenantContext.requireTenantId()
        val enabled = dto.cronEnabled ?: tenantCronEnabled[tenantId] ?: true
        val merged = linkedMapOf<String, Any?>("cronEnabled" to enabled)
        var row = configMapper.selectOne(QueryWrapper<ProxyConfigEntity>().eq("config_key", healthConfigKey))
        if (row != null) {
            row.configJson = merged
            configMapper.updateById(row)
        } else {
            row = ProxyConfigEntity().apply { this.tenantId = tenantId; configKey = healthConfigKey; configValue = ""; description = "健康检查配置"; configJson = merged }
            configMapper.insert(row)
        }
        reloadConfig()
        log.info("健康检查配置已更新: {}", merged)
        proxyPoolService.publishConfigChanged()
        return merged
    }

    private fun reloadConfig() {
        val rows = TenantContext.runIgnore { configMapper.selectList(QueryWrapper<ProxyConfigEntity>().eq("config_key", healthConfigKey)) }
        tenantCronEnabled = rows.associate { (it.tenantId ?: 0) to ((it.configJson?.get("cronEnabled") as? Boolean) ?: true) }
    }

    // ========== 定时全量检查（leader 抢锁）==========

    @Scheduled(cron = "0 */2 * * * *")
    fun cronCheckAllProxies() {
        runCatching {
            TenantContext.runIgnore {
                val proxies = proxyPoolService.getEnabledProxyConfigs()
                val estimatedMs = Math.ceil(proxies.size.toDouble() / concurrency).toLong() * healthCheckTimeout + 10_000
                val ttl = Duration.ofMillis(maxOf(estimatedMs, 30_000))
                val token = distributedLock.tryAcquire(ProxyPoolKeys.HEALTH_CHECK_LOCK, ttl) ?: return@runIgnore
                try {
                    checkAllProxies(true)
                } finally {
                    distributedLock.release(ProxyPoolKeys.HEALTH_CHECK_LOCK, token)
                }
            }
        }.onFailure { log.warn("健康检查定时任务执行失败", it) }
    }

    // 手动全量检查（带分布式锁防重复）；已有在跑返回 false
    fun tryManualCheckAll(): Boolean {
        val proxies = proxyPoolService.getEnabledProxyConfigs()
        val estimatedMs = Math.ceil(proxies.size.toDouble() / concurrency).toLong() * healthCheckTimeout + 10_000
        val ttl = Duration.ofMillis(maxOf(estimatedMs, 30_000))
        val token = distributedLock.tryAcquire(ProxyPoolKeys.HEALTH_CHECK_LOCK, ttl) ?: return false
        try {
            checkAllProxies(); return true
        } finally {
            distributedLock.release(ProxyPoolKeys.HEALTH_CHECK_LOCK, token)
        }
    }

    fun checkAllProxies(cronOnly: Boolean = false) {
        val proxies = proxyPoolService.getEnabledProxyConfigs().filter { !cronOnly || tenantCronEnabled[it.tenantId] != false }
        if (proxies.isEmpty()) return
        log.info("开始健康检查，共 {} 个代理", proxies.size)
        val pool = Executors.newFixedThreadPool(minOf(concurrency, proxies.size))
        val healthy = AtomicInteger(0)
        try {
            val futures = proxies.map { proxy ->
                pool.submit {
                    TenantContext.runWithTenant(proxy.tenantId) {
                        val result = checkProxy(proxy)
                        proxyPoolService.onHealthChanged(proxy.id, result.healthy)
                        runCatching { recordHealthCheck(proxy.id, result) }.onFailure { log.warn("记录健康检查历史失败", it) }
                        if (result.healthy) healthy.incrementAndGet()
                    }
                }
            }
            futures.forEach { it.get() }
        } finally {
            pool.shutdown()
        }
        log.info("健康检查完成: 健康 {}, 不健康 {}", healthy.get(), proxies.size - healthy.get())
    }

    // ========== 单个检查 ==========

    data class HealthCheckResult(
        val healthy: Boolean, val latencyMs: Int, val statusCode: Int? = null,
        val error: String? = null, val request: Map<String, String>? = null,
    )

    fun checkProxy(proxy: ProxyPoolService.ProxyStaticConfig): HealthCheckResult {
        val start = System.currentTimeMillis()
        val reqCtx = mapOf("url" to healthCheckUrl, "method" to "HEAD", "proxy" to proxy.url)
        return try {
            val fp = tlsService.toTlsConnectOptions((proxyPoolService.getEffectiveTransportConfig(proxy.id, null)["tlsFingerprintProfileId"] as? Number)?.toInt())
            val res = ProxyConnector.httpRequest("HEAD", healthCheckUrl, proxy.url, healthCheckTimeout, fp)
            val latency = (System.currentTimeMillis() - start).toInt()
            val healthy = res.statusCode in 200..399
            proxyPoolService.recordResult(proxy.id, "health_check", healthy, latency, res.statusCode, if (healthy) null else ProxyErrorClassify.fromStatus(res.statusCode), true)
            HealthCheckResult(healthy, latency, res.statusCode, request = reqCtx)
        } catch (e: Exception) {
            val latency = (System.currentTimeMillis() - start).toInt()
            log.warn("代理 {} ({}) 健康检查失败 [{}ms]: {}", proxy.name, proxy.url, latency, e.message, e)
            proxyPoolService.recordResult(proxy.id, "health_check", false, latency, null, ProxyErrorClassify.fromError(null, e), true)
            HealthCheckResult(false, latency, error = e.message, request = reqCtx)
        }
    }

    fun checkProxyById(proxyId: Int): HealthCheckResult {
        val proxy = proxyPoolService.getProxyConfig(proxyId) ?: throw BizErrors.bizError("NOT_FOUND")
        val result = checkProxy(proxy)
        proxyPoolService.onHealthChanged(proxyId, result.healthy)
        recordHealthCheck(proxyId, result)
        return result
    }

    // 批量检查 URL（不需先创建代理）
    fun checkProxyUrls(urls: List<String>): List<Map<String, Any?>> {
        val pool = Executors.newFixedThreadPool(minOf(concurrency, urls.size).coerceAtLeast(1))
        try {
            return urls.map { url ->
                pool.submit<Map<String, Any?>> {
                    val start = System.currentTimeMillis()
                    try {
                        val res = ProxyConnector.httpRequest("HEAD", healthCheckUrl, url, healthCheckTimeout, null)
                        val latency = (System.currentTimeMillis() - start).toInt()
                        mapOf("url" to url, "healthy" to (res.statusCode in 200..399), "latencyMs" to latency)
                    } catch (e: Exception) {
                        mapOf("url" to url, "healthy" to false, "latencyMs" to (System.currentTimeMillis() - start).toInt(), "error" to e.message)
                    }
                }
            }.map { it.get() }
        } finally {
            pool.shutdown()
        }
    }

    // ========== 健康历史（Redis List）==========

    fun recordHealthCheck(proxyId: Int, result: HealthCheckResult) {
        val key = ProxyPoolKeys.healthHistory(proxyId)
        val entry = mapper.writeValueAsString(linkedMapOf(
            "time" to java.time.Instant.now().toString(),
            "healthy" to result.healthy, "latencyMs" to result.latencyMs,
            "statusCode" to result.statusCode, "error" to result.error,
            "request" to result.request?.let { it + ("proxy" to maskProxyUrl(it["proxy"] ?: "")) },
        ))
        redis.opsForList().leftPush(key, entry)
        redis.opsForList().trim(key, 0, ProxyPoolKeys.HEALTH_HISTORY_MAX - 1)
        redis.expire(key, ProxyPoolKeys.HEALTH_HISTORY_TTL)
    }

    fun getHealthHistory(proxyId: Int): List<Map<String, Any?>> {
        proxyPoolService.findById(proxyId)
        val list = redis.opsForList().range(ProxyPoolKeys.healthHistory(proxyId), 0, -1) ?: emptyList()
        return list.mapNotNull { runCatching { @Suppress("UNCHECKED_CAST") (mapper.readValue(it, Map::class.java) as Map<String, Any?>) }.getOrNull() }
            .filter { it["time"] != null }
    }

    fun clearHealthHistory(proxyId: Int) {
        proxyPoolService.findById(proxyId)
        redis.delete(ProxyPoolKeys.healthHistory(proxyId))
    }

    // ========== 质量检测 ==========

    fun checkProxyQuality(proxyId: Int): Map<String, Any?> {
        val proxy = proxyPoolService.getProxyConfig(proxyId) ?: throw BizErrors.bizError("NOT_FOUND")
        val fp = tlsService.toTlsConnectOptions((proxyPoolService.getEffectiveTransportConfig(proxy.id, null)["tlsFingerprintProfileId"] as? Number)?.toInt())
        val items = ArrayList<MutableMap<String, Any?>>()
        var exitIp = ""; var exitRegion = ""; var baseLatencyMs = 0

        // 1. 基础连通性（获取出口 IP）
        val baseItem = checkQualityTarget("base_connectivity") {
            val start = System.currentTimeMillis()
            try {
                val res = ProxyConnector.httpRequest("GET", "http://ip-api.com/json/?fields=query,country,regionName", proxy.url, 8_000, fp)
                val latency = (System.currentTimeMillis() - start).toInt()
                val data = runCatching { mapper.readTree(res.body) }.getOrNull()
                if (res.statusCode == 200 && data?.get("query") != null) {
                    exitIp = data.get("query").asText()
                    exitRegion = listOf(data.get("country")?.asText(), data.get("regionName")?.asText()).filterNot { it.isNullOrBlank() }.joinToString(" / ")
                    baseLatencyMs = latency
                    mutableMapOf("status" to "pass", "httpStatus" to 200, "latencyMs" to latency, "message" to "出口 IP: $exitIp")
                } else {
                    mutableMapOf("status" to "fail", "httpStatus" to res.statusCode, "latencyMs" to latency, "message" to "意外状态码 ${res.statusCode}")
                }
            } catch (e: Exception) {
                val start2 = System.currentTimeMillis()
                val res2 = ProxyConnector.httpRequest("GET", "https://httpbin.org/ip", proxy.url, 8_000, fp)
                val latency2 = (System.currentTimeMillis() - start2).toInt()
                val data2 = runCatching { mapper.readTree(res2.body) }.getOrNull()
                if (res2.statusCode == 200 && data2?.get("origin") != null) {
                    exitIp = data2.get("origin").asText(); baseLatencyMs = latency2
                    mutableMapOf("status" to "pass", "httpStatus" to 200, "latencyMs" to latency2, "message" to "出口 IP: $exitIp (httpbin)")
                } else {
                    mutableMapOf("status" to "fail", "httpStatus" to res2.statusCode, "latencyMs" to latency2, "message" to "无法获取出口 IP")
                }
            }
        }
        items.add(baseItem)

        // 2-5. 上游并行检测
        val pool = Executors.newFixedThreadPool(4)
        try {
            val tasks = listOf(
                Triple("openai", "https://api.openai.com/v1/models", listOf(200, 401)),
                Triple("anthropic", "https://api.anthropic.com/v1/messages", listOf(401, 405, 400)),
                Triple("gemini", "https://generativelanguage.googleapis.com/\$discovery/rest", listOf(200)),
                Triple("codex", "https://codex.openai.com/v1/responses", listOf(401)),
            )
            val futures = tasks.map { (target, url, allowed) ->
                pool.submit<MutableMap<String, Any?>> {
                    checkQualityTarget(target) {
                        val start = System.currentTimeMillis()
                        val res = if (target == "codex")
                            ProxyConnector.httpRequest("POST", url, proxy.url, 10_000, fp, body = "{}", extraHeaders = mapOf("content-type" to "application/json"))
                        else ProxyConnector.httpRequest("GET", url, proxy.url, 10_000, fp)
                        judgeUpstream(res.statusCode, (System.currentTimeMillis() - start).toInt(), allowed)
                    }
                }
            }
            items.addAll(futures.map { it.get() })
        } finally {
            pool.shutdown()
        }

        var score = 100
        for (item in items) {
            when (item["status"]) { "warn" -> score -= 10; "fail" -> score -= 22 }
        }
        score = maxOf(0, score)
        val grade = when { score >= 90 -> "A"; score >= 75 -> "B"; score >= 60 -> "C"; score >= 40 -> "D"; else -> "F" }
        val passCount = items.count { it["status"] == "pass" }
        val warnCount = items.count { it["status"] == "warn" }
        val failCount = items.count { it["status"] == "fail" }

        for (item in items) {
            val ctx = "quality_${item["target"]}"
            val success = item["status"] == "pass"
            val errorType = if (success) null else ((item["_errorType"] as? String) ?: ProxyErrorClassify.fromStatus(item["httpStatus"] as? Int))
            proxyPoolService.recordResult(proxyId, ctx, success, (item["latencyMs"] as? Int) ?: 0, item["httpStatus"] as? Int, errorType, true)
            item.remove("_errorType")
        }

        return mapOf(
            "proxyId" to proxyId, "score" to score, "grade" to grade,
            "summary" to "通过 $passCount 项，告警 $warnCount 项，失败 $failCount 项",
            "exitIp" to exitIp, "exitRegion" to exitRegion, "baseLatencyMs" to baseLatencyMs,
            "checkedAt" to System.currentTimeMillis(), "items" to items,
        )
    }

    private fun checkQualityTarget(target: String, fn: () -> MutableMap<String, Any?>): MutableMap<String, Any?> {
        val start = System.currentTimeMillis()
        return try {
            fn().apply { put("target", target) }
        } catch (e: Exception) {
            mutableMapOf("target" to target, "status" to "fail", "latencyMs" to (System.currentTimeMillis() - start).toInt(),
                "message" to (e.message?.take(200) ?: "失败"), "_errorType" to ProxyErrorClassify.fromError(null, e))
        }
    }

    private fun judgeUpstream(httpStatus: Int, latencyMs: Int, allowed: List<Int>): MutableMap<String, Any?> {
        if (httpStatus == 403) return mutableMapOf("status" to "fail", "httpStatus" to httpStatus, "latencyMs" to latencyMs, "message" to "IP 被封禁")
        if (httpStatus == 429) return mutableMapOf("status" to "warn", "httpStatus" to httpStatus, "latencyMs" to latencyMs, "message" to "被限流 (429)")
        if (httpStatus in allowed) {
            val status = if (httpStatus in 200..299) "pass" else "warn"
            return mutableMapOf("status" to status, "httpStatus" to httpStatus, "latencyMs" to latencyMs, "message" to if (status == "pass") "正常" else "可达 ($httpStatus)")
        }
        return mutableMapOf("status" to "fail", "httpStatus" to httpStatus, "latencyMs" to latencyMs, "message" to "非预期状态码 $httpStatus")
    }

    private fun maskProxyUrl(url: String): String = try {
        val u = URI(url)
        val userInfo = if (u.userInfo != null) "***:***@" else ""
        "${u.scheme}://$userInfo${u.host}:${u.port}"
    } catch (e: Exception) { url }
}
