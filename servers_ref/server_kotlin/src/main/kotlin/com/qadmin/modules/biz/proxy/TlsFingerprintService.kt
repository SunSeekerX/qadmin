package com.qadmin.modules.biz.proxy

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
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
import org.springframework.data.redis.listener.ChannelTopic
import org.springframework.data.redis.listener.RedisMessageListenerContainer
import org.springframework.scheduling.annotation.Scheduled
import org.springframework.stereotype.Service
import java.net.InetSocketAddress
import java.net.Socket
import java.util.concurrent.ConcurrentHashMap
import javax.net.ssl.SNIHostName
import javax.net.ssl.SSLSocket
import javax.net.ssl.SSLSocketFactory

// TLS 指纹配置服务（对标 NestJS tls_fingerprint.service.ts）。
// 缓存启用配置 + Pub/Sub 失效广播 + 60s 版本轮询兜底。
// 内置种子由 init.sql 提供（id 10-14），本端不重复 seed（启动禁 DDL/种子）。
// testProfile 用 JSSE 建 TLS 验证握手；JSSE 局限见 ProxyConnector 头注释。
@Service
class TlsFingerprintService(
    private val repo: TlsFingerprintProfileMapper,
    private val redis: StringRedisTemplate,
) : MessageListener {
    private val log = LoggerFactory.getLogger(javaClass)
    private val profileCache = ConcurrentHashMap<Int, TlsFingerprintProfileEntity>()
    @Volatile private var enabledProfiles: Map<Int, List<TlsFingerprintProfileEntity>> = emptyMap()
    @Volatile private var localVersion = 0L
    private var container: RedisMessageListenerContainer? = null

    @PostConstruct
    fun init() {
        runCatching {
            reloadCache()
            container = RedisMessageListenerContainer().apply {
                setConnectionFactory(redis.requiredConnectionFactory)
                afterPropertiesSet(); start()
                addMessageListener(this@TlsFingerprintService, ChannelTopic(ProxyPoolKeys.TLS_FP_CHANGED_CHANNEL))
            }
        }.onFailure { log.error("TLS 指纹服务初始化失败", it) }
    }

    @PreDestroy
    fun shutdown() {
        runCatching { container?.stop(); container?.destroy() }.onFailure { log.warn("停止 TLS 指纹监听容器失败", it) }
    }

    override fun onMessage(message: Message, pattern: ByteArray?) {
        runCatching { reloadCache() }.onFailure { log.error("重载 TLS 指纹缓存失败", it) }
    }

    @Scheduled(fixedRate = 60_000)
    fun syncVersion() {
        runCatching {
            val v = (redis.opsForValue().get(ProxyPoolKeys.TLS_FP_VERSION) ?: "0").toLongOrNull() ?: 0
            if (v > localVersion) reloadCache()
        }.onFailure { log.warn("同步 TLS 指纹版本失败", it) }
    }

    private fun reloadCache() {
        val version = (redis.opsForValue().get(ProxyPoolKeys.TLS_FP_VERSION) ?: "0").toLongOrNull() ?: 0
        val profiles = TenantContext.runIgnore { repo.selectList(null) }
        profileCache.clear()
        val enabled = ArrayList<TlsFingerprintProfileEntity>()
        for (p in profiles) {
            p.id?.let { profileCache[it] = p }
            if (p.status == 1) enabled.add(p)
        }
        enabledProfiles = enabled.groupBy { it.tenantId ?: 0 }
        localVersion = version
        log.info("TLS 指纹配置缓存已加载: {} 个, {} 个启用", profiles.size, enabled.size)
    }

    private fun notifyChanged() {
        val v = redis.opsForValue().increment(ProxyPoolKeys.TLS_FP_VERSION) ?: 1
        redis.convertAndSend(ProxyPoolKeys.TLS_FP_CHANGED_CHANNEL, v.toString())
    }

    // 热路径：profileId → TLS 连接选项（0=不启用 -1=随机 >0=指定）
    fun toTlsConnectOptions(profileId: Int?): Map<String, Any?> {
        if (profileId == null || profileId == 0) return emptyMap()
        val tenantId = TenantContext.requireTenantId()
        val profile = if (profileId == -1) {
            val own = enabledProfiles[tenantId].orEmpty()
            val builtins = if (tenantId == 0) emptyList() else enabledProfiles[0].orEmpty().filter { it.isBuiltin == 1 }
            (own + builtins).randomOrNull()
        } else profileCache[profileId] ?: findById(profileId)
        profile ?: return emptyMap()
        if (profile.tenantId != tenantId && !(profile.tenantId == 0 && profile.isBuiltin == 1)) throw BizErrors.bizError("NOT_FOUND")
        val opts = LinkedHashMap<String, Any?>()
        profile.ciphers?.let { opts["ciphers"] = it }
        profile.ecdhCurve?.let { opts["ecdhCurve"] = it }
        profile.sigalgs?.let { opts["sigalgs"] = it }
        profile.alpnProtocols?.let { opts["ALPNProtocols"] = it }
        profile.minVersion?.let { opts["minVersion"] = it }
        profile.maxVersion?.let { opts["maxVersion"] = it }
        return opts
    }

    // ========== CRUD ==========

    private fun profileQuery(shared: Boolean): QueryWrapper<TlsFingerprintProfileEntity> {
        val query = QueryWrapper<TlsFingerprintProfileEntity>()
        val tenantId = TenantContext.requireTenantId()
        return if (shared) query.and { it.eq("tenant_id", tenantId).or { builtin -> builtin.eq("tenant_id", 0).eq("is_builtin", 1) } }
        else query.eq("tenant_id", tenantId)
    }

    fun findAll(): List<TlsFingerprintProfileEntity> =
        repo.selectList(profileQuery(true).orderByAsc("sort").orderByAsc("id"))

    fun findById(id: Int): TlsFingerprintProfileEntity = repo.selectOne(profileQuery(true).eq("id", id)) ?: throw BizErrors.bizError("NOT_FOUND")

    fun create(dto: CreateTlsFingerprintProfileDto): TlsFingerprintProfileEntity {
        val name = dto.name?.takeIf { it.isNotBlank() } ?: throw ApiException("配置名称不能为空")
        val e = TlsFingerprintProfileEntity().apply {
            tenantId = TenantContext.requireTenantId()
            this.name = name; description = dto.description; ciphers = dto.ciphers
            ecdhCurve = dto.ecdhCurve; sigalgs = dto.sigalgs; alpnProtocols = dto.alpnProtocols
            minVersion = dto.minVersion; maxVersion = dto.maxVersion
            isBuiltin = 0; status = 1; sort = 0
        }
        repo.insert(e)
        notifyChanged()
        return e
    }

    fun update(id: Int, dto: UpdateTlsFingerprintProfileDto): TlsFingerprintProfileEntity {
        val exist = repo.selectOne(profileQuery(false).eq("id", id)) ?: throw BizErrors.bizError("NOT_FOUND")
        dto.name?.let { exist.name = it }
        dto.description?.let { exist.description = it }
        dto.ciphers?.let { exist.ciphers = it }
        dto.ecdhCurve?.let { exist.ecdhCurve = it }
        dto.sigalgs?.let { exist.sigalgs = it }
        dto.alpnProtocols?.let { exist.alpnProtocols = it }
        dto.minVersion?.let { exist.minVersion = it }
        dto.maxVersion?.let { exist.maxVersion = it }
        dto.status?.let { exist.status = it }
        dto.sort?.let { exist.sort = it }
        repo.updateById(exist)
        notifyChanged()
        return repo.selectById(id)
    }

    fun remove(id: Int) {
        val profile = repo.selectOne(profileQuery(false).eq("id", id)) ?: throw BizErrors.bizError("NOT_FOUND")
        if (profile.isBuiltin == 1) throw ApiException("内置配置不可删除")
        repo.deleteById(id)
        notifyChanged()
    }

    // ========== 测试 ==========

    // 按 profile 建直连 TLS（不经代理）验证握手，返回协商出的 protocol/cipher（对齐 NestJS testProfile）
    fun testProfile(host: String, port: Int, profileId: Int?): Map<String, Any?> {
        val fp = toTlsConnectOptions(profileId)
        var sock: Socket? = null
        return try {
            val base = Socket()
            base.connect(InetSocketAddress(host, port), 10_000)
            val factory = SSLSocketFactory.getDefault() as SSLSocketFactory
            val ssl = factory.createSocket(base, host, port, true) as SSLSocket
            sock = ssl
            ssl.soTimeout = 10_000
            val params = ssl.sslParameters
            params.serverNames = listOf(SNIHostName(host))
            (fp["ALPNProtocols"] as? List<*>)?.let { params.applicationProtocols = it.map { p -> p.toString() }.toTypedArray() }
            ssl.sslParameters = params
            ssl.startHandshake()
            val session = ssl.session
            mapOf(
                "protocol" to (session.protocol ?: "unknown"),
                "cipher" to (session.cipherSuite ?: "unknown"),
                "authorized" to true,
                "note" to "JSSE 尽力握手；无法复刻浏览器 ClientHello 字节级指纹（GREASE/扩展顺序）",
            )
        } catch (e: Exception) {
            mapOf("protocol" to "error", "cipher" to "error", "authorized" to false, "error" to (e.message ?: "握手失败"))
        } finally {
            runCatching { sock?.close() }
        }
    }
}
