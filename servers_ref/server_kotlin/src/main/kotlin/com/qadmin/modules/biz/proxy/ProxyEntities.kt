package com.qadmin.modules.biz.proxy

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.baomidou.mybatisplus.extension.handlers.JacksonTypeHandler
import com.qadmin.common.BaseEntity
import java.time.LocalDateTime

// 代理池实体（对标 NestJS proxy.entities.ts）。继承 BaseEntity，审计列由 MetaObjectHandler 填充(UTC)。
// 程序关联无外键。JSON 列用 JacksonTypeHandler（autoResultMap=true），读写为对象。物理删除。

// 代理状态
object ProxyStatus {
    const val ENABLED = 1
    const val DISABLED = 2
    const val FAULT = 3
}

// 代理池表
@TableName(value = "biz_proxy", autoResultMap = true)
class ProxyPoolEntity : BaseEntity() {
    @TableField("tenant_id")
    var tenantId: Int? = null
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var name: String? = null
    var url: String? = null
    var status: Int? = ProxyStatus.ENABLED

    @TableField("is_healthy")
    var isHealthy: Int? = 1

    @TableField("last_health_check")
    var lastHealthCheck: LocalDateTime? = null

    @TableField("health_check_failures")
    var healthCheckFailures: Int? = 0

    @TableField("total_requests")
    var totalRequests: Long? = 0

    @TableField("success_requests")
    var successRequests: Long? = 0

    @TableField("avg_latency_ms")
    var avgLatencyMs: Int? = 0

    @TableField("base_weight")
    var baseWeight: Int? = 30

    var tier: Int? = 3

    @TableField("soft_concurrency_limit")
    var softConcurrencyLimit: Int? = 0

    @TableField("hard_concurrency_limit")
    var hardConcurrencyLimit: Int? = 0

    @TableField("last_capacity_probe")
    var lastCapacityProbe: LocalDateTime? = null

    // 传输层配置（per-proxy override）；JSON 对象
    @TableField(value = "transport_config", typeHandler = JacksonTypeHandler::class)
    var transportConfig: MutableMap<String, Any?>? = null

    @TableField("expires_at")
    var expiresAt: LocalDateTime? = null

    @TableField("fallback_mode")
    var fallbackMode: String? = "none"

    @TableField("backup_proxy_id")
    var backupProxyId: Int? = null

    @TableField("expiry_warn_days")
    var expiryWarnDays: Int? = 0
}

// 代理分组
@TableName(value = "biz_proxy_group", autoResultMap = true)
class ProxyGroupEntity : BaseEntity() {
    @TableField("tenant_id")
    var tenantId: Int? = null
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var name: String? = null
    var description: String? = null
    var status: Int? = 1
    var sort: Int? = 0

    @TableField(value = "transport_config", typeHandler = JacksonTypeHandler::class)
    var transportConfig: MutableMap<String, Any?>? = null
}

// 代理-分组关联（程序关联，无外键）
@TableName("biz_proxy_group_rel")
class ProxyGroupRelEntity : BaseEntity() {
    @TableField("tenant_id")
    var tenantId: Int? = null
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null

    @TableField("proxy_id")
    var proxyId: Int? = null

    @TableField("group_id")
    var groupId: Int? = null
}

// TLS 指纹配置
@TableName(value = "biz_tls_fingerprint_profile", autoResultMap = true)
class TlsFingerprintProfileEntity : BaseEntity() {
    @TableField("tenant_id")
    var tenantId: Int? = null
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var name: String? = null
    var description: String? = null
    var ciphers: String? = null

    @TableField("ecdh_curve")
    var ecdhCurve: String? = null

    var sigalgs: String? = null

    @TableField(value = "alpn_protocols", typeHandler = JacksonTypeHandler::class)
    var alpnProtocols: MutableList<String>? = null

    @TableField("min_version")
    var minVersion: String? = null

    @TableField("max_version")
    var maxVersion: String? = null

    @TableField("enable_grease")
    var enableGrease: Int? = 0

    // Go utls 专用 uint16 数组，Kotlin 不消费，只透传不破坏
    @TableField(value = "cipher_suites_raw", typeHandler = JacksonTypeHandler::class)
    var cipherSuitesRaw: MutableList<Int>? = null

    @TableField(value = "curves_raw", typeHandler = JacksonTypeHandler::class)
    var curvesRaw: MutableList<Int>? = null

    @TableField(value = "point_formats", typeHandler = JacksonTypeHandler::class)
    var pointFormats: MutableList<Int>? = null

    @TableField(value = "signature_algs_raw", typeHandler = JacksonTypeHandler::class)
    var signatureAlgsRaw: MutableList<Int>? = null

    @TableField(value = "supported_versions", typeHandler = JacksonTypeHandler::class)
    var supportedVersions: MutableList<Int>? = null

    @TableField(value = "key_share_groups", typeHandler = JacksonTypeHandler::class)
    var keyShareGroups: MutableList<Int>? = null

    @TableField(value = "psk_modes", typeHandler = JacksonTypeHandler::class)
    var pskModes: MutableList<Int>? = null

    @TableField(value = "extensions", typeHandler = JacksonTypeHandler::class)
    var extensions: MutableList<Int>? = null

    @TableField("is_builtin")
    var isBuiltin: Int? = 0

    var status: Int? = 1
    var sort: Int? = 0
}

// 代理池模块配置（health_check / transport）
@TableName(value = "biz_proxy_config", autoResultMap = true)
class ProxyConfigEntity : BaseEntity() {
    @TableField("tenant_id")
    var tenantId: Int? = null
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null

    @TableField("config_key")
    var configKey: String? = null

    @TableField("config_value")
    var configValue: String? = null

    var description: String? = null

    @TableField(value = "config_json", typeHandler = JacksonTypeHandler::class)
    var configJson: MutableMap<String, Any?>? = null
}
