package com.qadmin.modules.biz.proxy

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.ApiException
import com.qadmin.common.TimeUtil
import com.qadmin.common.TenantContext
import com.qadmin.modules.system.i18n.BizErrors
import com.qadmin.config.AppProps
import com.qadmin.shared.DistributedLock
import com.qadmin.shared.ProxyPoolKeys
import com.qadmin.shared.WorkerRegistry
import jakarta.annotation.PostConstruct
import jakarta.annotation.PreDestroy
import org.slf4j.LoggerFactory
import org.springframework.data.redis.connection.Message
import org.springframework.data.redis.connection.MessageListener
import org.springframework.data.redis.core.ScanOptions
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.data.redis.core.RedisCallback
import org.springframework.data.redis.connection.ReturnType
import org.springframework.data.redis.core.script.DefaultRedisScript
import org.springframework.data.redis.listener.ChannelTopic
import org.springframework.data.redis.listener.RedisMessageListenerContainer
import org.springframework.scheduling.annotation.Scheduled
import org.springframework.stereotype.Service
import java.time.Instant
import java.time.LocalDateTime
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicBoolean

// 代理池主服务（对标 NestJS ProxyPoolService）。
// 职责：MySQL 权威 + L1 内存缓存 + Redis 共享态（configs/groups/members/route version）+ 运行态聚合。
// 写路径：MySQL → Redis → INCR routeVersion → PUBLISH config-changed（其他后端 5s 内感知）。
// 运行态(stats) Hash 是跨后端契约：各后端按 SHARD_ID field 写自己的分片，读回聚合全局视图。
// Kotlin 基座无数据面转发，路由表 AliasTable 未移植；保留运行态以支撑健康探测写入 + context-stats。
@Service
class ProxyPoolService(
    private val proxyMapper: ProxyPoolMapper,
    private val groupMapper: ProxyGroupMapper,
    private val relMapper: ProxyGroupRelMapper,
    private val configMapper: ProxyConfigMapper,
    private val redis: StringRedisTemplate,
    private val distributedLock: DistributedLock,
    private val workerRegistry: WorkerRegistry,
    private val mapper: ObjectMapper,
    private val statsChService: ProxyStatsChService,
    private val appProps: AppProps,
    private val tlsService: TlsFingerprintService,
) : MessageListener {
    private val log = LoggerFactory.getLogger(javaClass)

    // 跨实例唯一分片 ID（对齐 NestJS SHARD_ID = hostname_instance_pid）
    private val shardId: String = "${workerRegistry.workerId}_${ProcessHandle.current().pid()}"

    // L1 内存
    private val proxyConfigs = ConcurrentHashMap<Int, ProxyStaticConfig>()
    private val tenantProxyIds = ConcurrentHashMap<Int, MutableSet<Int>>()
    private val proxyStateKeys = ConcurrentHashMap<Int, MutableSet<String>>()
    private val groupConfigs = ConcurrentHashMap<Int, GroupConfig>()
    private val groupProxyIds = ConcurrentHashMap<Int, MutableSet<Int>>()
    private val proxyTransportConfigs = ConcurrentHashMap<Int, Map<String, Any?>>()
    private val groupTransportConfigs = ConcurrentHashMap<Int, Map<String, Any?>>()
    private val tenantTransportConfigs = ConcurrentHashMap<Int, Map<String, Any?>>()
    @Volatile private var localVersion = 0L

    // 运行态 per "proxyId:contextKey"
    private val proxyStates = ConcurrentHashMap<String, ProxyRuntimeState>()
    private val statsDirty = ConcurrentHashMap.newKeySet<String>()

    // ClickHouse 日志缓冲（对齐 NestJS requestLogRing/switchLogBuffer + 上限）。
    // 用 ConcurrentLinkedQueue + size 上限：recordResult 在健康 cron 多线程并发调用，push 须线程安全；
    // size() 对 CLQ 是 O(n)，故用 AtomicInteger 计数避免每次 push 遍历。
    private val requestLogRing = java.util.concurrent.ConcurrentLinkedQueue<ProxyRequestLogEntry>()
    private val requestLogRingSize = java.util.concurrent.atomic.AtomicInteger(0)
    private val switchLogBuffer = java.util.concurrent.ConcurrentLinkedQueue<ProxySwitchLogEntry>()
    private val switchLogBufferSize = java.util.concurrent.atomic.AtomicInteger(0)
    // flush 重入保护（10s 定时 + shutdown drain 互斥）
    private val isFlushingCh = AtomicBoolean(false)

    // 配置变更回调（health service 搭车 reload）
    private val configChangedCallbacks = ArrayList<() -> Unit>()

    private var subContainer: RedisMessageListenerContainer? = null

    // ========== 静态配置数据结构（跨后端契约 JSON 形状）==========
    class GroupConfig(val id: Int, val tenantId: Int, val name: String, val status: Int, val transportConfig: Map<String, Any?>?)

    class ProxyStaticConfig {
        var id: Int = 0
        var tenantId: Int = 0
        var name: String = ""
        var url: String = ""
        var status: Int = 1
        var isHealthy: Boolean = true
        var baseWeight: Int = 30
        var tier: Int = 3
        var groupIds: MutableList<Int> = mutableListOf()
        var softConcurrencyLimit: Int = 0
        var hardConcurrencyLimit: Int = 0
        var transportConfig: Map<String, Any?>? = null
        var expiresAtMs: Long? = null
        var fallbackMode: String = "none"
        var backupProxyId: Int? = null
        var expiryWarnDays: Int = 0
    }

    @PostConstruct
    fun init() {
        runCatching {
            loadFromDatabase()
            loadGlobalTransportConfig()
            ensureRedisState()
            restoreRuntimeStates()
            subscribePubSub()
            log.info(
                "代理池初始化完成: {} 个代理, {} 个分组, {} 个运行态",
                proxyConfigs.size, groupConfigs.size, proxyStates.size,
            )
        }.onFailure { e ->
            log.error("代理池初始化失败", e)
        }
    }

    @PreDestroy
    fun shutdown() {
        runCatching {
            syncStatsToRedis()
            drainClickHouseSync()
            subContainer?.stop()
            subContainer?.destroy()
        }.onFailure { log.warn("代理池关闭失败", it) }
    }

    // ========== 初始化 ==========

    private fun loadFromDatabase() {
        val (proxies, groups, rels) = TenantContext.runIgnore {
            Triple(proxyMapper.selectList(null),
                groupMapper.selectList(QueryWrapper<ProxyGroupEntity>().orderByAsc("sort").orderByAsc("id")),
                relMapper.selectList(null))
        }

        proxyConfigs.clear(); groupProxyIds.clear(); groupConfigs.clear()
        tenantProxyIds.clear()
        proxyTransportConfigs.clear(); groupTransportConfigs.clear()

        val proxyGroupMap = HashMap<Int, MutableList<Int>>()
        for (rel in rels) {
            val pid = rel.proxyId ?: continue
            val gid = rel.groupId ?: continue
            proxyGroupMap.getOrPut(pid) { mutableListOf() }.add(gid)
            groupProxyIds.getOrPut(gid) { ConcurrentHashMap.newKeySet() }.add(pid)
        }
        for (p in proxies) {
            val id = p.id ?: continue
            cacheProxyConfig(buildStaticConfig(p, proxyGroupMap[id] ?: mutableListOf()))
            p.transportConfig?.let { proxyTransportConfigs[id] = it }
        }
        for (g in groups) {
            val id = g.id ?: continue
            groupConfigs[id] = GroupConfig(id, g.tenantId ?: 0, g.name ?: "", g.status ?: 1, g.transportConfig)
            g.transportConfig?.let { groupTransportConfigs[id] = it }
        }
        log.info("从数据库加载: {} 个代理, {} 个分组, {} 个关联", proxies.size, groups.size, rels.size)
    }

    private fun buildStaticConfig(p: ProxyPoolEntity, groupIds: List<Int>): ProxyStaticConfig {
        val c = ProxyStaticConfig()
        c.id = p.id ?: 0
        c.tenantId = p.tenantId ?: 0
        c.name = p.name ?: ""
        c.url = p.url ?: ""
        c.status = p.status ?: 1
        c.isHealthy = (p.isHealthy ?: 1) == 1
        c.baseWeight = p.baseWeight ?: 30
        c.tier = p.tier ?: 3
        c.groupIds = groupIds.toMutableList()
        c.softConcurrencyLimit = p.softConcurrencyLimit ?: 0
        c.hardConcurrencyLimit = p.hardConcurrencyLimit ?: 0
        c.transportConfig = p.transportConfig
        c.expiresAtMs = p.expiresAt?.toInstant(ZoneOffset.UTC)?.toEpochMilli()
        c.fallbackMode = p.fallbackMode ?: "none"
        c.backupProxyId = p.backupProxyId
        c.expiryWarnDays = p.expiryWarnDays ?: 0
        return c
    }

    // configs Hash JSON（跨后端契约形状，对齐 Go ProxyStaticConfig，transportConfig omitempty）
    private fun staticConfigJson(c: ProxyStaticConfig): String {
        val n = mapper.createObjectNode()
        n.put("id", c.id); n.put("name", c.name); n.put("url", c.url)
        n.put("tenantId", c.tenantId)
        n.put("status", c.status); n.put("isHealthy", c.isHealthy)
        n.put("baseWeight", c.baseWeight); n.put("tier", c.tier)
        n.set<com.fasterxml.jackson.databind.JsonNode>("groupIds", mapper.valueToTree(c.groupIds))
        n.put("softConcurrencyLimit", c.softConcurrencyLimit)
        n.put("hardConcurrencyLimit", c.hardConcurrencyLimit)
        if (c.transportConfig != null) n.set<com.fasterxml.jackson.databind.JsonNode>("transportConfig", mapper.valueToTree(c.transportConfig))
        c.expiresAtMs?.let { n.put("expiresAtMs", it) }
        n.put("fallbackMode", c.fallbackMode)
        c.backupProxyId?.let { n.put("backupProxyId", it) }
        n.put("expiryWarnDays", c.expiryWarnDays)
        return mapper.writeValueAsString(n)
    }

    private fun groupJson(g: GroupConfig): String {
        val n = mapper.createObjectNode()
        n.put("id", g.id); n.put("name", g.name); n.put("status", g.status)
        n.put("tenantId", g.tenantId)
        if (g.transportConfig != null) n.set<com.fasterxml.jackson.databind.JsonNode>("transportConfig", mapper.valueToTree(g.transportConfig))
        return mapper.writeValueAsString(n)
    }

    // 启动 seed-if-absent：Redis 为空则抢锁从 MySQL 种子（HSETNX 不覆盖共享 key）
    private fun ensureRedisState() {
        val exists = redis.hasKey(ProxyPoolKeys.CONFIGS)
        if (exists == true) {
            localVersion = (redis.opsForValue().get(ProxyPoolKeys.ROUTE_VERSION) ?: "0").toLongOrNull() ?: 0
            return
        }
        val result = distributedLock.withLock(ProxyPoolKeys.LOCK_SEED, ProxyPoolKeys.SYNC_LOCK_TTL) {
            if (redis.hasKey(ProxyPoolKeys.CONFIGS) == true) {
                localVersion = (redis.opsForValue().get(ProxyPoolKeys.ROUTE_VERSION) ?: "0").toLongOrNull() ?: 0
            } else {
                seedConfigsToRedis()
            }
        }
        if (result == null && localVersion == 0L) {
            Thread.sleep(2000)
            localVersion = (redis.opsForValue().get(ProxyPoolKeys.ROUTE_VERSION) ?: "0").toLongOrNull() ?: 0
        }
    }

    private fun seedConfigsToRedis() {
        for ((id, c) in proxyConfigs) {
            redis.opsForHash<String, String>().putIfAbsent(ProxyPoolKeys.CONFIGS, id.toString(), staticConfigJson(c))
        }
        for ((id, g) in groupConfigs) {
            redis.opsForHash<String, String>().putIfAbsent(ProxyPoolKeys.GROUPS, id.toString(), groupJson(g))
        }
        for ((gid, pids) in groupProxyIds) {
            if (pids.isNotEmpty()) redis.opsForSet().add(ProxyPoolKeys.groupMembers(gid), *pids.map { it.toString() }.toTypedArray())
        }
        redis.opsForValue().setIfAbsent(ProxyPoolKeys.ROUTE_VERSION, "1")
        localVersion = (redis.opsForValue().get(ProxyPoolKeys.ROUTE_VERSION) ?: "0").toLongOrNull() ?: 0
        log.info("配置已 seed 到 Redis, version={}", localVersion)
    }

    // 从 Redis 恢复运行态（聚合活跃分片，2 分钟窗口）
    private fun restoreRuntimeStates() {
        proxyStates.clear()
        proxyStateKeys.clear()
        val now = System.currentTimeMillis()
        var restored = 0
        for (key in scanKeys(ProxyPoolKeys.STATS_PATTERN)) {
            val suffix = key.substring(ProxyPoolKeys.STATS_PREFIX_VAL.length)
            if (suffix.endsWith(ProxyPoolKeys.STATS_PROBE_SUFFIX)) continue
            val colon = suffix.indexOf(':')
            if (colon < 0) continue
            val proxyId = suffix.substring(0, colon).toIntOrNull() ?: continue
            val ctx = suffix.substring(colon + 1)
            if (ctx.isEmpty()) continue
            runCatching {
                val shardMap = redis.opsForHash<String, String>().entries(key)
                if (shardMap.isEmpty()) return@runCatching
                val active = shardMap.values.mapNotNull { json ->
                    runCatching { ProxyRuntimeState.deserialize(proxyId, ctx, json, mapper) }.getOrNull()
                }.filter { now - it.lastActive <= 120_000 }
                if (active.isEmpty()) return@runCatching
                val newest = active.maxByOrNull { it.lastActive }!!
                mergeShards(newest, active, proxyId)
                redis.expire(key, java.time.Duration.ofSeconds(120))
                proxyStates["$proxyId:$ctx"] = newest
                proxyStateKeys.getOrPut(proxyId) { ConcurrentHashMap.newKeySet() }.add("$proxyId:$ctx")
                redis.execute(DefaultRedisScript(ProxyPoolKeys.WRITE_STATS_LUA, Long::class.javaObjectType),
                    listOf(key, ProxyPoolKeys.statsKeys(proxyId)), "", "", ProxyPoolKeys.STATS_TTL_SECONDS.toString())
                restored++
            }.onFailure { log.warn("恢复运行态失败", it) }
        }
        log.info("从 Redis 恢复 {} 个运行态", restored)
    }

    // 聚合多分片：熔断器取最严，慢启动取最早，权重按聚合统计重算
    private fun mergeShards(target: ProxyRuntimeState, all: List<ProxyRuntimeState>, proxyId: Int) {
        if (all.size <= 1) return
        val severity = mapOf(CircuitState.CLOSED to 0, CircuitState.HALF_OPEN to 1, CircuitState.OPEN to 2)
        for (s in all) {
            if ((severity[s.circuitBreaker.state] ?: 0) > (severity[target.circuitBreaker.state] ?: 0)) {
                target.circuitBreaker = s.circuitBreaker
            }
        }
        for (s in all) {
            if (s.slowStart.active && (!target.slowStart.active || s.slowStart.startTime < target.slowStart.startTime)) {
                target.slowStart = s.slowStart
            }
        }
        val config = proxyConfigs[proxyId]
        if (config != null) target.weight = ProxyWeight.compute(config.baseWeight, target)
    }

    // ========== Pub/Sub ==========

    private fun subscribePubSub() {
        subContainer = RedisMessageListenerContainer().apply {
            setConnectionFactory(redis.requiredConnectionFactory)
            afterPropertiesSet()
            start()
            addMessageListener(this@ProxyPoolService, ChannelTopic(ProxyPoolKeys.CONFIG_CHANGED_CHANNEL))
        }
    }

    override fun onMessage(message: Message, pattern: ByteArray?) {
        runCatching { handleConfigChanged() }.onFailure {
            log.error("处理配置变更失败", it)
        }
    }

    private fun handleConfigChanged() {
        val remote = (redis.opsForValue().get(ProxyPoolKeys.ROUTE_VERSION) ?: "0").toLongOrNull() ?: 0
        if (remote <= localVersion) return
        reloadFromRedis()
        localVersion = remote
        log.debug("[proxy] 配置已从 Redis 重载 version={}", localVersion)
        for (cb in configChangedCallbacks) runCatching { cb() }.onFailure { log.warn("配置变更回调执行失败", it) }
    }

    private fun reloadFromRedis() {
        val configsRaw = redis.opsForHash<String, String>().entries(ProxyPoolKeys.CONFIGS)
        val groupsRaw = redis.opsForHash<String, String>().entries(ProxyPoolKeys.GROUPS)
        proxyConfigs.clear(); proxyTransportConfigs.clear()
        tenantProxyIds.clear()
        for ((id, json) in configsRaw) {
            runCatching {
                val c = parseStaticConfig(json)
                cacheProxyConfig(c)
                c.transportConfig?.let { proxyTransportConfigs[c.id] = it }
            }.onFailure { log.warn("解析代理配置失败", it) }
        }
        groupConfigs.clear(); groupTransportConfigs.clear()
        for ((id, json) in groupsRaw) {
            runCatching {
                val n = mapper.readTree(json)
                val gid = n.get("id").asInt()
                @Suppress("UNCHECKED_CAST")
                val tc = n.get("transportConfig")?.let { mapper.convertValue(it, Map::class.java) as Map<String, Any?> }
                groupConfigs[gid] = GroupConfig(gid, n.get("tenantId")?.asInt() ?: 0, n.get("name")?.asText() ?: "", n.get("status")?.asInt() ?: 1, tc)
                tc?.let { groupTransportConfigs[gid] = it }
            }.onFailure { log.warn("解析分组配置失败", it) }
        }
        groupProxyIds.clear()
        for (gid in groupConfigs.keys) {
            val members = redis.opsForSet().members(ProxyPoolKeys.groupMembers(gid)) ?: emptySet()
            if (members.isNotEmpty()) {
                val set = ConcurrentHashMap.newKeySet<Int>()
                members.mapNotNullTo(set) { it.toIntOrNull() }
                groupProxyIds[gid] = set
            }
        }
        loadGlobalTransportConfig()
    }

    private fun parseStaticConfig(json: String): ProxyStaticConfig {
        val n = mapper.readTree(json)
        val c = ProxyStaticConfig()
        c.id = n.get("id").asInt()
        c.tenantId = n.get("tenantId")?.asInt() ?: 0
        c.name = n.get("name")?.asText() ?: ""
        c.url = n.get("url")?.asText() ?: ""
        c.status = n.get("status")?.asInt() ?: 1
        c.isHealthy = n.get("isHealthy")?.asBoolean() ?: true
        c.baseWeight = n.get("baseWeight")?.asInt() ?: 30
        c.tier = n.get("tier")?.asInt() ?: 3
        c.groupIds = n.get("groupIds")?.mapNotNull { it.asInt() }?.toMutableList() ?: mutableListOf()
        c.softConcurrencyLimit = n.get("softConcurrencyLimit")?.asInt() ?: 0
        c.hardConcurrencyLimit = n.get("hardConcurrencyLimit")?.asInt() ?: 0
        @Suppress("UNCHECKED_CAST")
        c.transportConfig = n.get("transportConfig")?.let { mapper.convertValue(it, Map::class.java) as Map<String, Any?> }
        c.expiresAtMs = n.get("expiresAtMs")?.asLong()
        c.fallbackMode = n.get("fallbackMode")?.asText() ?: "none"
        c.backupProxyId = n.get("backupProxyId")?.asInt()
        c.expiryWarnDays = n.get("expiryWarnDays")?.asInt() ?: 0
        return c
    }

    fun onConfigChanged(cb: () -> Unit) { configChangedCallbacks.add(cb) }

    // 发布配置变更（INCR routeVersion + PUBLISH）
    fun publishConfigChanged() {
        localVersion = redis.opsForValue().increment(ProxyPoolKeys.ROUTE_VERSION) ?: (localVersion + 1)
        redis.convertAndSend(ProxyPoolKeys.CONFIG_CHANGED_CHANNEL, localVersion.toString())
    }

    // TTL 兜底：每 5 分钟检查版本漂移
    @Scheduled(cron = "0 */5 * * * *")
    fun checkVersionDrift() {
        runCatching {
            val remote = (redis.opsForValue().get(ProxyPoolKeys.ROUTE_VERSION) ?: "0").toLongOrNull() ?: 0
            if (remote > localVersion) handleConfigChanged()
        }.onFailure { log.warn("检查版本漂移失败", it) }
    }

    // 定时态刷新：熔断恢复 + 慢启动权重递增 + 本地 GC（对齐 NestJS refreshRuntimeStates 5s）
    @Scheduled(fixedRate = 5000)
    fun refreshRuntimeStates() {
        val now = System.currentTimeMillis()
        for ((stateKey, state) in proxyStates) {
            val config = proxyConfigs[state.proxyId] ?: continue
            if (now - state.lastActive > 120_000) {
                proxyStates.remove(stateKey); proxyStateKeys[state.proxyId]?.remove(stateKey); statsDirty.remove(stateKey); continue
            }
            if (state.circuitBreaker.state == CircuitState.OPEN && state.circuitBreaker.checkHalfOpen()) {
                state.weight = ProxyWeight.compute(config.baseWeight, state)
                statsDirty.add(stateKey)
            }
            if (state.slowStart.isActive()) {
                val old = state.weight
                state.weight = ProxyWeight.compute(config.baseWeight, state)
                if (state.weight != old) statsDirty.add(stateKey)
            }
        }
    }

    // ========== 反馈请求结果（健康/质量探测调用）==========

    fun recordResult(proxyId: Int, contextKey: String, success: Boolean, latencyMs: Int, statusCode: Int?, errorType: String?, successIsTransport: Boolean) {
        if (!ProxyErrorClassify.validateContextKey(contextKey)) return
        val config = getProxyConfig(proxyId) ?: return
        val stateKey = "$proxyId:$contextKey"
        val state = proxyStates.getOrPut(stateKey) { ProxyRuntimeState(proxyId, contextKey) }
        proxyStateKeys.getOrPut(proxyId) { ConcurrentHashMap.newKeySet() }.add(stateKey)
        val transportOk = if (successIsTransport) success else ProxyErrorClassify.isTransportOk(success, statusCode)
        val resolvedErr = if (transportOk) null else (errorType ?: ProxyErrorClassify.fromStatus(statusCode))
        state.record(transportOk, latencyMs, resolvedErr)
        if (resolvedErr == "goaway") return
        state.weight = ProxyWeight.compute(config.baseWeight, state)
        statsDirty.add(stateKey)

        // ClickHouse ring buffer: 请求级明细（ok/et 按传输层口径，业务 4xx/5xx 记为已送达 ok）。
        // 上限保护：满则丢弃（对齐 NestJS length < LIMIT 判断）。push 线程安全（健康 cron 多线程并发）。
        if (requestLogRingSize.get() < REQUEST_LOG_RING_LIMIT) {
            val et = if (transportOk) "ok" else (resolvedErr ?: "other")
            requestLogRing.add(ProxyRequestLogEntry(System.currentTimeMillis(), proxyId, contextKey, if (transportOk) 1 else 0, latencyMs, et, config.tenantId))
            requestLogRingSize.incrementAndGet()
        }
    }

    // 记录代理切换事件（纯内存 buffer，定时 flush 到 ClickHouse）。对齐 NestJS recordProxySwitch。
    // Kotlin 基座无数据面转发，本方法留 API + buffer 供未来/外部调用；eventTime 用 UTC 毫秒墙钟。
    fun recordProxySwitch(
        proxyIdFrom: Int, proxyIdTo: Int, contextKey: String, switchSource: String,
        channelId: Int, channelKeyId: Int, reason: String, detail: String,
    ) {
        if (switchLogBufferSize.get() >= SWITCH_LOG_BUFFER_LIMIT) return
        val eventTime = SWITCH_TIME_FMT.format(Instant.now().atZone(ZoneOffset.UTC))
        switchLogBuffer.add(ProxySwitchLogEntry(eventTime, proxyIdFrom, proxyIdTo, contextKey, switchSource, channelId, channelKeyId, reason, detail, TenantContext.requireTenantId()))
        switchLogBufferSize.incrementAndGet()
    }

    // 健康状态变更（健康检查 await 调用）：更新 DB + L1 + Redis configs + 广播
    fun onHealthChanged(proxyId: Int, healthy: Boolean) {
        val config = proxyConfigs[proxyId] ?: return
        if (healthy) {
            proxyMapper.updateById(ProxyPoolEntity().apply {
                id = proxyId; isHealthy = 1; healthCheckFailures = 0
                lastHealthCheck = nowUtc()
            })
            if (!config.isHealthy) {
                config.isHealthy = true
                redis.opsForHash<String, String>().put(ProxyPoolKeys.CONFIGS, proxyId.toString(), staticConfigJson(config))
                for ((k, s) in proxyStates) {
                    if (k.startsWith("$proxyId:")) {
                        s.slowStart.start()
                        s.weight = ProxyWeight.compute(config.baseWeight, s)
                    }
                }
                publishConfigChanged()
            }
            return
        }
        // 不健康：原子 +1 失败计数
        proxyMapper.update(null, com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper<ProxyPoolEntity>()
            .setSql("health_check_failures = health_check_failures + 1")
            .set("last_health_check", nowUtc()).set("update_time", nowUtc())
            .eq("id", proxyId))
        val p = proxyMapper.selectById(proxyId) ?: return
        if ((p.healthCheckFailures ?: 0) >= 3 && config.isHealthy) {
            proxyMapper.updateById(ProxyPoolEntity().apply { id = proxyId; isHealthy = 0 })
            config.isHealthy = false
            redis.opsForHash<String, String>().put(ProxyPoolKeys.CONFIGS, proxyId.toString(), staticConfigJson(config))
            publishConfigChanged()
        }
    }

    // 5s 运行态回写 Redis（写本分片 + SCAN 读回聚合）
    @Scheduled(fixedRate = 5000)
    fun syncStatsToRedis() {
        runCatching {
            val dirty = HashSet(statsDirty)
            statsDirty.removeAll(dirty)
            val records = dirty.mapNotNull { key -> proxyStates[key]?.let { Triple(it.proxyId, key, it.serialize(mapper)) } }
            for (batch in records.chunked(500)) {
                redis.executePipelined(RedisCallback<Any> { connection ->
                    for ((proxyId, stateKey, json) in batch) {
                        connection.scriptingCommands().eval<Long>(
                            ProxyPoolKeys.WRITE_STATS_LUA.toByteArray(), ReturnType.INTEGER, 2,
                            (ProxyPoolKeys.STATS_PREFIX_VAL + stateKey).toByteArray(),
                            ProxyPoolKeys.statsKeys(proxyId).toByteArray(), shardId.toByteArray(), json.toByteArray(),
                            ProxyPoolKeys.STATS_TTL_SECONDS.toString().toByteArray())
                    }
                    null
                })
            }
        }.onFailure { log.warn("运行态回写 Redis 失败", it) }
    }

    // ========== ClickHouse flush ==========

    // 10s 批量 flush 请求/切换日志到 CH（对齐 NestJS flushProxyStatsToClickHouse）。
    // 重入保护：上次未完成则跳过；CH 不可用/写失败时回填 buffer（受上限裁剪）不丢、不崩，CH 旁路不影响健康主流程。
    // 不受 disableCron 控制——buffer 是本进程本地内存，每个实例必须 flush 自己的（手动健康检查/质量检查也产生日志，对齐 NestJS：flush 是独立 @Cron，与健康检查配置无关）。
    @Scheduled(fixedRate = 10_000)
    fun flushProxyStatsToClickHouse() {
        if (!isFlushingCh.compareAndSet(false, true)) return
        try {
            flushRequestLogs()
            flushSwitchLogs()
        } finally {
            isFlushingCh.set(false)
        }
    }

    // 取出全部请求日志写 CH；失败回填头部（保留 buffer 已有的新条目，整体裁剪到上限）
    private fun flushRequestLogs() {
        val batch = drainQueue(requestLogRing, requestLogRingSize)
        if (batch.isEmpty()) return
        try {
            statsChService.insertRequestLogs(batch)
        } catch (e: Exception) {
            log.warn("代理请求日志 CH flush 失败，回填 {} 条: {}", batch.size, e.message, e)
            refillFront(requestLogRing, requestLogRingSize, batch, REQUEST_LOG_RING_LIMIT)
        }
    }

    private fun flushSwitchLogs() {
        val batch = drainQueue(switchLogBuffer, switchLogBufferSize)
        if (batch.isEmpty()) return
        try {
            statsChService.insertSwitchLogs(batch)
        } catch (e: Exception) {
            log.warn("切换日志 CH flush 失败，回填 {} 条: {}", batch.size, e.message, e)
            refillFront(switchLogBuffer, switchLogBufferSize, batch, SWITCH_LOG_BUFFER_LIMIT)
        }
    }

    // 原子取空队列：poll 直到空（并发 push 的新条目下轮再取），同步扣减计数
    private fun <T> drainQueue(q: java.util.concurrent.ConcurrentLinkedQueue<T>, size: java.util.concurrent.atomic.AtomicInteger): List<T> {
        val out = ArrayList<T>()
        while (true) {
            val item = q.poll() ?: break
            out.add(item)
            size.decrementAndGet()
        }
        return out
    }

    // 失败回填：batch 放回头部（在并发新增条目之前），整体裁剪到上限丢弃溢出
    private fun <T> refillFront(q: java.util.concurrent.ConcurrentLinkedQueue<T>, size: java.util.concurrent.atomic.AtomicInteger, batch: List<T>, limit: Int) {
        val rest = drainQueue(q, size)
        val merged = ArrayList<T>(batch.size + rest.size).apply { addAll(batch); addAll(rest) }
        val kept = if (merged.size > limit) merged.subList(0, limit) else merged
        q.addAll(kept)
        size.addAndGet(kept.size)
    }

    // shutdown drain：同步落盘剩余日志（@PreDestroy shutdown 调用）。两批独立 try，失败记日志不抛。
    private fun drainClickHouseSync() {
        val requestBatch = drainQueue(requestLogRing, requestLogRingSize)
        if (requestBatch.isNotEmpty()) {
            try {
                statsChService.insertRequestLogs(requestBatch)
            } catch (e: Exception) {
                log.error("shutdown 请求日志落盘失败 ({} 条丢失): {}", requestBatch.size, e.message, e)
            }
        }
        val switchBatch = drainQueue(switchLogBuffer, switchLogBufferSize)
        if (switchBatch.isNotEmpty()) {
            try {
                statsChService.insertSwitchLogs(switchBatch)
            } catch (e: Exception) {
                log.error("shutdown 切换日志落盘失败 ({} 条丢失): {}", switchBatch.size, e.message, e)
            }
        }
    }

    // ========== 配置查询（供健康检查/上游消费）==========

    private fun cacheProxyConfig(config: ProxyStaticConfig) {
        proxyConfigs[config.id]?.let { old -> tenantProxyIds[old.tenantId]?.remove(config.id) }
        proxyConfigs[config.id] = config
        tenantProxyIds.getOrPut(config.tenantId) { ConcurrentHashMap.newKeySet() }.add(config.id)
    }

    private fun visibleProxyConfigs(): Collection<ProxyStaticConfig> {
        if (TenantContext.isIgnore()) return proxyConfigs.values
        val tenantId = TenantContext.requireTenantId()
        return (tenantProxyIds[tenantId] ?: emptySet()).mapNotNull { proxyConfigs[it]?.takeIf { config -> config.tenantId == tenantId } }
    }

    fun getProxyConfig(proxyId: Int): ProxyStaticConfig? = proxyConfigs[proxyId]?.takeIf {
        TenantContext.isIgnore() || it.tenantId == TenantContext.requireTenantId()
    }
    fun getEnabledProxyConfigs(): List<ProxyStaticConfig> = visibleProxyConfigs().filter { it.status == ProxyStatus.ENABLED }

    fun getEffectiveTransportConfig(proxyId: Int?, groupId: Int?): Map<String, Any?> {
        if (proxyId != null && getProxyConfig(proxyId) == null) throw BizErrors.bizError("NOT_FOUND")
        if (groupId != null) {
            val group = groupConfigs[groupId] ?: throw BizErrors.bizError("NOT_FOUND")
            if (!TenantContext.isIgnore() && group.tenantId != TenantContext.requireTenantId()) throw BizErrors.bizError("NOT_FOUND")
        }
        return ProxyTransportDefaults.resolve(getTransportConfig(), groupId?.let { groupTransportConfigs[it] }, proxyId?.let { proxyTransportConfigs[it] })
    }

    private fun validateReferences(backupId: Int?, transport: Map<String, Any?>?) {
        if (backupId != null && backupId > 0) findById(backupId)
        val profileId = (transport?.get("tlsFingerprintProfileId") as? Number)?.toInt() ?: 0
        if (profileId > 0) tlsService.findById(profileId)
    }

    private fun requireProxyIds(ids: List<Int>) {
        if (ids.isNotEmpty() && proxyMapper.selectCount(QueryWrapper<ProxyPoolEntity>().`in`("id", ids)) != ids.distinct().size.toLong())
            throw BizErrors.bizError("NOT_FOUND")
    }

    // ========== CRUD ==========

    private fun nowUtc(): LocalDateTime = LocalDateTime.now(ZoneOffset.UTC)

    private fun sanitizeTransport(tc: Map<String, Any?>?): MutableMap<String, Any?>? {
        if (tc == null) return null
        val cleaned = LinkedHashMap<String, Any?>()
        for ((k, v) in tc) if (v != null) cleaned[k] = v
        return if (cleaned.isEmpty()) null else cleaned
    }

    // 业务时区时间字符串 → UTC LocalDateTime；空串=清除
    private fun parseExpiry(s: String?): Pair<Boolean, LocalDateTime?> {
        if (s == null) return false to null
        if (s.isBlank()) return true to null
        val utc = TimeUtil.bizStringToUtc(s)
        return true to utc
    }

    fun create(dto: CreateProxyDto): ProxyPoolEntity {
        validateReferences(dto.backupProxyId, dto.transportConfig)
        val name = dto.name?.takeIf { it.isNotBlank() } ?: throw ApiException("代理名称不能为空")
        val url = dto.url?.takeIf { it.isNotBlank() } ?: throw ApiException("代理地址不能为空")
        val e = ProxyPoolEntity().apply {
            tenantId = TenantContext.requireTenantId()
            this.name = name; this.url = url; this.remark = dto.remark
            dto.baseWeight?.let { baseWeight = it }
            dto.tier?.let { tier = it }
            transportConfig = sanitizeTransport(dto.transportConfig)
            val (setExp, exp) = parseExpiry(dto.expiresAt); if (setExp) expiresAt = exp
            dto.fallbackMode?.let { fallbackMode = it }
            backupProxyId = dto.backupProxyId
            dto.expiryWarnDays?.let { expiryWarnDays = it }
        }
        proxyMapper.insert(e)
        reloadProxyConfig(e.id!!)
        syncSingleProxyToRedis(e.id!!)
        publishConfigChanged()
        return e
    }

    fun createMany(items: List<CreateProxyItemDto>?): Map<String, Any?> {
        if (items.isNullOrEmpty()) return mapOf("created" to 0, "failed" to 0, "createdIds" to emptyList<Int>(), "errors" to emptyList<Any>())
        val urlPattern = Regex("^(https?|socks5\\+tls|socks5h|socks5)://([^:@]+:[^:@]+@)?[^:/?#]+:\\d+$", RegexOption.IGNORE_CASE)
        val valid = ArrayList<CreateProxyItemDto>()
        val errors = ArrayList<Map<String, Any?>>()
        items.forEachIndexed { i, item ->
            val url = item.url?.trim()
            when {
                url.isNullOrEmpty() -> errors.add(mapOf("index" to i, "url" to item.url, "reason" to "URL 为空"))
                !urlPattern.matches(url) -> errors.add(mapOf("index" to i, "url" to url, "reason" to "URL 格式错误，需要 protocol://host:port"))
                else -> valid.add(CreateProxyItemDto().apply { name = item.name; this.url = url })
            }
        }
        if (valid.isEmpty()) return mapOf("created" to 0, "failed" to errors.size, "createdIds" to emptyList<Int>(), "errors" to errors)
        val createdIds = ArrayList<Int>()
        for (item in valid) {
            val e = ProxyPoolEntity().apply { tenantId = TenantContext.requireTenantId(); name = item.name; url = item.url }
            proxyMapper.insert(e)
            e.id?.let { createdIds.add(it); reloadProxyConfig(it); syncSingleProxyToRedis(it) }
        }
        publishConfigChanged()
        return mapOf("created" to createdIds.size, "failed" to errors.size, "createdIds" to createdIds, "errors" to errors)
    }

    fun update(id: Int, dto: UpdateProxyDto): ProxyPoolEntity {
        val exist = findById(id)
        validateReferences(dto.backupProxyId, dto.transportConfig)
        dto.name?.let { exist.name = it }
        dto.url?.let { exist.url = it }
        dto.status?.let { exist.status = it }
        dto.remark?.let { exist.remark = it }
        dto.baseWeight?.let { exist.baseWeight = it }
        dto.tier?.let { exist.tier = it }
        if (dto.transportConfig != null) exist.transportConfig = sanitizeTransport(dto.transportConfig)
        val (setExp, exp) = parseExpiry(dto.expiresAt); if (setExp) exist.expiresAt = exp
        dto.fallbackMode?.let { exist.fallbackMode = it }
        if (dto.backupProxyId != null) exist.backupProxyId = dto.backupProxyId
        dto.expiryWarnDays?.let { exist.expiryWarnDays = it }
        proxyMapper.updateById(exist)
        reloadProxyConfig(id)
        syncSingleProxyToRedis(id)
        publishConfigChanged()
        return proxyMapper.selectById(id)
    }

    fun delete(id: Int) = withGroupWriteLock {
        findById(id)
        removeProxyFromMemory(id)
        relMapper.delete(QueryWrapper<ProxyGroupRelEntity>().eq("proxy_id", id))
        proxyMapper.deleteById(id)
        redis.opsForHash<String, String>().delete(ProxyPoolKeys.CONFIGS, id.toString())
        publishConfigChanged()
    }

    fun deleteMany(ids: List<Int>) {
        if (ids.isEmpty()) return
        withGroupWriteLock {
            requireProxyIds(ids)
            for (id in ids) removeProxyFromMemory(id)
            relMapper.delete(QueryWrapper<ProxyGroupRelEntity>().`in`("proxy_id", ids))
            proxyMapper.deleteByIds(ids)
            redis.opsForHash<String, String>().delete(ProxyPoolKeys.CONFIGS, *ids.map { it.toString() }.toTypedArray())
            publishConfigChanged()
        }
    }

    fun findAll(query: QueryProxyDto): Pair<List<ProxyPoolEntity>, Long> {
        val wrapper = QueryWrapper<ProxyPoolEntity>()
        query.name?.takeIf { it.isNotBlank() }?.let { wrapper.like("name", it) }
        query.status?.let { wrapper.eq("status", it) }
        query.isHealthy?.let { wrapper.eq("is_healthy", it) }
        wrapper.orderByDesc("id")
        val page: Page<ProxyPoolEntity> = Page(query.pageNum.coerceAtLeast(1), query.pageSize.coerceIn(1, 1000))
        val result = proxyMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    fun findById(id: Int): ProxyPoolEntity = proxyMapper.selectById(id) ?: throw BizErrors.bizError("NOT_FOUND")

    private fun reloadProxyConfig(id: Int) {
        val p = proxyMapper.selectById(id) ?: run { removeProxyFromMemory(id); return }
        val groupIds = relMapper.selectList(QueryWrapper<ProxyGroupRelEntity>().eq("proxy_id", id)).mapNotNull { it.groupId }
        cacheProxyConfig(buildStaticConfig(p, groupIds))
        if (p.transportConfig != null) proxyTransportConfigs[id] = p.transportConfig!! else proxyTransportConfigs.remove(id)
    }

    private fun syncSingleProxyToRedis(id: Int) {
        val c = proxyConfigs[id] ?: return
        redis.opsForHash<String, String>().put(ProxyPoolKeys.CONFIGS, id.toString(), staticConfigJson(c))
    }

    private fun removeProxyFromMemory(id: Int) {
        val config = proxyConfigs.remove(id)
        config?.let { tenantProxyIds[it.tenantId]?.remove(id) }
        proxyTransportConfigs.remove(id)
        proxyStateKeys.remove(id)?.forEach { proxyStates.remove(it); statsDirty.remove(it) }
        config?.groupIds?.forEach { groupProxyIds[it]?.remove(id) }
    }

    // ========== init 聚合数据 ==========

    fun getInitData(healthConfig: Map<String, Any?>): Map<String, Any?> {
        val proxies = proxyMapper.selectList(QueryWrapper<ProxyPoolEntity>().orderByDesc("id"))
        val groups = groupMapper.selectList(QueryWrapper<ProxyGroupEntity>().orderByAsc("sort").orderByAsc("id"))
        val rels = relMapper.selectList(null)
        val proxyGroups = HashMap<Int, MutableList<Int>>()
        for (rel in rels) {
            val pid = rel.proxyId ?: continue
            proxyGroups.getOrPut(pid) { mutableListOf() }.add(rel.groupId ?: continue)
        }
        return mapOf(
            "proxies" to mapOf("rows" to proxies, "total" to proxies.size),
            "groups" to mapOf("rows" to groups),
            "proxyGroups" to proxyGroups,
            "healthCheckConfig" to healthConfig,
            "transportConfig" to getTransportConfig(),
        )
    }

    // ========== 全局传输配置 ==========

    private fun loadGlobalTransportConfig() {
        val rows = TenantContext.runIgnore { configMapper.selectList(QueryWrapper<ProxyConfigEntity>().eq("config_key", "transport")) }
        tenantTransportConfigs.clear()
        for (row in rows) tenantTransportConfigs[row.tenantId ?: 0] = row.configJson ?: emptyMap()
    }

    fun getTransportConfig(): Map<String, Any?> = LinkedHashMap(tenantTransportConfigs[TenantContext.requireTenantId()] ?: emptyMap())

    fun updateTransportConfig(dto: UpdateTransportConfigDto): Map<String, Any?> {
        val partial = transportDtoToMap(dto)
        validateReferences(null, partial)
        val tenantId = TenantContext.requireTenantId()
        val merged = LinkedHashMap<String, Any?>(getTransportConfig())
        for ((k, v) in partial) if (v != null) merged[k] = v
        var row = configMapper.selectOne(QueryWrapper<ProxyConfigEntity>().eq("config_key", "transport"))
        if (row != null) {
            row.configJson = merged
            configMapper.updateById(row)
        } else {
            row = ProxyConfigEntity().apply { this.tenantId = tenantId; configKey = "transport"; configValue = ""; description = "传输层配置"; configJson = merged }
            configMapper.insert(row)
        }
        tenantTransportConfigs[tenantId] = merged
        publishConfigChanged()
        return merged
    }

    private fun transportDtoToMap(dto: UpdateTransportConfigDto): Map<String, Any?> = buildMap {
        dto.tcpNoDelay?.let { put("tcpNoDelay", it) }
        dto.tcpKeepAlive?.let { put("tcpKeepAlive", it) }
        dto.tcpKeepAliveInitialDelay?.let { put("tcpKeepAliveInitialDelay", it) }
        dto.connections?.let { put("connections", it) }
        dto.pipelining?.let { put("pipelining", it) }
        dto.allowH2?.let { put("allowH2", it) }
        dto.keepAliveTimeout?.let { put("keepAliveTimeout", it) }
        dto.keepAliveMaxTimeout?.let { put("keepAliveMaxTimeout", it) }
        dto.headersTimeout?.let { put("headersTimeout", it) }
        dto.bodyTimeout?.let { put("bodyTimeout", it) }
        dto.socksTimeout?.let { put("socksTimeout", it) }
        dto.maxCachedSessions?.let { put("maxCachedSessions", it) }
        dto.tlsFingerprintProfileId?.let { put("tlsFingerprintProfileId", it) }
        dto.socksTlsVerify?.let { put("socksTlsVerify", it) }
    }

    // ========== 分组管理 ==========

    fun findAllGroups(): List<ProxyGroupEntity> =
        groupMapper.selectList(QueryWrapper<ProxyGroupEntity>().orderByAsc("sort").orderByAsc("id"))

    fun createGroup(dto: CreateProxyGroupDto): ProxyGroupEntity {
        validateReferences(null, dto.transportConfig)
        val name = dto.name?.takeIf { it.isNotBlank() } ?: throw ApiException("分组名称不能为空")
        val e = ProxyGroupEntity().apply {
            tenantId = TenantContext.requireTenantId()
            this.name = name; description = dto.description
            dto.status?.let { status = it }
            dto.sort?.let { sort = it }
            transportConfig = sanitizeTransport(dto.transportConfig)
        }
        groupMapper.insert(e)
        val gc = GroupConfig(e.id!!, e.tenantId ?: 0, e.name ?: "", e.status ?: 1, e.transportConfig)
        groupConfigs[e.id!!] = gc
        e.transportConfig?.let { groupTransportConfigs[e.id!!] = it }
        redis.opsForHash<String, String>().put(ProxyPoolKeys.GROUPS, e.id.toString(), groupJson(gc))
        publishConfigChanged()
        return e
    }

    fun updateGroup(id: Int, dto: UpdateProxyGroupDto) {
        val exist = groupMapper.selectById(id) ?: throw BizErrors.bizError("NOT_FOUND")
        validateReferences(null, dto.transportConfig)
        dto.name?.let { exist.name = it }
        dto.description?.let { exist.description = it }
        dto.status?.let { exist.status = it }
        dto.sort?.let { exist.sort = it }
        if (dto.transportConfig != null) exist.transportConfig = sanitizeTransport(dto.transportConfig)
        groupMapper.updateById(exist)
        val g = groupMapper.selectById(id)
        if (g != null) {
            val gc = GroupConfig(g.id!!, g.tenantId ?: 0, g.name ?: "", g.status ?: 1, g.transportConfig)
            groupConfigs[id] = gc
            if (g.transportConfig != null) groupTransportConfigs[id] = g.transportConfig!! else groupTransportConfigs.remove(id)
            redis.opsForHash<String, String>().put(ProxyPoolKeys.GROUPS, id.toString(), groupJson(gc))
        }
        publishConfigChanged()
    }

    fun deleteGroup(id: Int) = withGroupWriteLock {
        groupMapper.selectById(id) ?: throw BizErrors.bizError("NOT_FOUND")
        relMapper.delete(QueryWrapper<ProxyGroupRelEntity>().eq("group_id", id))
        groupMapper.deleteById(id)
        groupConfigs.remove(id); groupTransportConfigs.remove(id)
        val affected = groupProxyIds.remove(id)
        redis.opsForHash<String, String>().delete(ProxyPoolKeys.GROUPS, id.toString())
        redis.delete(ProxyPoolKeys.groupMembers(id))
        affected?.forEach { pid ->
            proxyConfigs[pid]?.let { c ->
                c.groupIds = c.groupIds.filter { it != id }.toMutableList()
                redis.opsForHash<String, String>().put(ProxyPoolKeys.CONFIGS, pid.toString(), staticConfigJson(c))
            }
        }
        publishConfigChanged()
    }

    fun getProxyGroupIds(proxyId: Int): List<Int> {
        findById(proxyId)
        return relMapper.selectList(QueryWrapper<ProxyGroupRelEntity>().eq("proxy_id", proxyId)).mapNotNull { it.groupId }
    }

    fun getProxiesGroupIds(proxyIds: List<Int>?): Map<Int, List<Int>> {
        if (proxyIds.isNullOrEmpty()) return emptyMap()
        requireProxyIds(proxyIds)
        val rels = relMapper.selectList(QueryWrapper<ProxyGroupRelEntity>().`in`("proxy_id", proxyIds))
        val map = HashMap<Int, MutableList<Int>>()
        for (rel in rels) {
            val pid = rel.proxyId ?: continue
            map.getOrPut(pid) { mutableListOf() }.add(rel.groupId ?: continue)
        }
        return map
    }

    fun setProxyGroups(proxyId: Int, groupIds: List<Int>) = withGroupWriteLock {
        findById(proxyId)
        val oldGroupIds = relMapper.selectList(QueryWrapper<ProxyGroupRelEntity>().eq("proxy_id", proxyId)).mapNotNull { it.groupId }
        val uniqueIds = groupIds.distinct()
        if (uniqueIds.isNotEmpty()) {
            val existing = groupMapper.selectList(QueryWrapper<ProxyGroupEntity>().`in`("id", uniqueIds).select("id")).mapNotNull { it.id }.toSet()
            val invalid = uniqueIds.filter { it !in existing }
            if (invalid.isNotEmpty()) throw BizErrors.bizError("NOT_FOUND")
        }
        relMapper.delete(QueryWrapper<ProxyGroupRelEntity>().eq("proxy_id", proxyId))
        for (gid in uniqueIds) relMapper.insert(ProxyGroupRelEntity().apply { tenantId = TenantContext.requireTenantId(); this.proxyId = proxyId; groupId = gid })
        for (gid in oldGroupIds) groupProxyIds[gid]?.remove(proxyId)
        for (gid in uniqueIds) groupProxyIds.getOrPut(gid) { ConcurrentHashMap.newKeySet() }.add(proxyId)
        proxyConfigs[proxyId]?.let { it.groupIds = uniqueIds.toMutableList() }
        val removed = oldGroupIds.filter { it !in uniqueIds }
        val added = uniqueIds.filter { it !in oldGroupIds }
        for (gid in removed) redis.opsForSet().remove(ProxyPoolKeys.groupMembers(gid), proxyId.toString())
        for (gid in added) redis.opsForSet().add(ProxyPoolKeys.groupMembers(gid), proxyId.toString())
        proxyConfigs[proxyId]?.let { redis.opsForHash<String, String>().put(ProxyPoolKeys.CONFIGS, proxyId.toString(), staticConfigJson(it)) }
        publishConfigChanged()
    }

    // 分组写锁（deleteGroup/setProxyGroups/delete 共享）
    private fun <T> withGroupWriteLock(fn: () -> T): T {
        val token = distributedLock.tryAcquire(ProxyPoolKeys.LOCK_GROUP_WRITE, ProxyPoolKeys.GROUP_WRITE_LOCK_TTL)
            ?: throw ApiException("分组操作正在进行中，请稍后重试")
        try {
            return fn()
        } finally {
            distributedLock.release(ProxyPoolKeys.LOCK_GROUP_WRITE, token)
        }
    }

    // ========== 调试 ==========

    fun getRouteStats(): Map<String, Any?> {
        val states = visibleProxyConfigs().flatMap { proxyStateKeys[it.id] ?: emptySet() }.mapNotNull { proxyStates[it] }
        val contextKeys = states.map { it.contextKey }.toSet()
        return mapOf(
            "workerId" to workerRegistry.workerId,
            "version" to localVersion,
            "routeTableSize" to 0,
            "fallbackTableSize" to 0,
            "proxyStatesSize" to states.size,
            "contextKeys" to contextKeys,
        )
    }

    fun getProxyContextStats(proxyId: Int): Map<String, Any?> {
        findById(proxyId)
        val stats = ArrayList<Map<String, Any?>>()
        for (key in proxyStateKeys[proxyId] ?: emptySet()) {
            val state = proxyStates[key] ?: continue
            val s5 = state.window5m.getStats()
            stats.add(mapOf(
                "contextKey" to state.contextKey, "weight" to state.weight,
                "successRate" to s5.successRate, "avgLatencyMs" to s5.avgLatency,
                "circuitState" to state.circuitBreaker.state.code, "requests" to s5.requests,
            ))
        }
        return mapOf("workerId" to workerRegistry.workerId, "stats" to stats)
    }

    private fun scanKeys(pattern: String): List<String> {
        val result = ArrayList<String>()
        val options = ScanOptions.scanOptions().match(pattern).count(100).build()
        redis.scan(options).use { cursor -> while (cursor.hasNext()) result.add(cursor.next()) }
        return result
    }

    companion object {
        // CH 日志缓冲上限（对齐 NestJS REQUEST_LOG_RING_LIMIT / SWITCH_LOG_BUFFER_LIMIT）
        private const val REQUEST_LOG_RING_LIMIT = 50_000
        private const val SWITCH_LOG_BUFFER_LIMIT = 5_000
        // 切换日志 eventTime：CH DateTime64(3) 墙钟字符串(UTC, 毫秒精度)
        private val SWITCH_TIME_FMT: DateTimeFormatter = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss.SSS")
    }
}
