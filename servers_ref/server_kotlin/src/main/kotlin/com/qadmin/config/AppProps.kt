package com.qadmin.config

import org.springframework.boot.context.properties.ConfigurationProperties

// 应用配置（绑定 application.yml 的 app.*）。必填项缺失则启动失败（不设防御性默认）。
@ConfigurationProperties(prefix = "app")
data class AppProps(
    val env: String,
    val apiPrefix: String,
    val isDemoEnv: Boolean,
    val isOpenDoc: Boolean,
    val uploadPath: String,
    val jwtSecret: String,
    val tokenPeriod: Long,
    val fieldEncryptKey: String,
    val disableCron: Boolean,
    val publicDomain: String,
    // i18n 错误码契约开关（对齐 NestJS env I18N_ENABLED/I18N_DEFAULT_LANG/I18N_FORCE_LANG）
    val i18nEnabled: Boolean,
    val i18nDefaultLang: String,
    // 强制单语言（优先级最高，非空即锁定）；空串视为未设置
    val i18nForceLang: String,
    // 性能诊断公开通道开关（env MON_DIAG_PUBLIC_ENABLED，默认 false → /monitor/diag/* 全 404）
    val monDiagPublicEnabled: Boolean,
    // ClickHouse（仅分析用，弱依赖）：缺失/连不上不阻塞启动，端点降级（对齐 NestJS env.clickhouse*）
    val clickhouse: ClickHouseProps,
    val adminSessionMaxPeriod: Long,
    val adminSessionIdlePeriod: Long,
) {
    val sessionMaxSeconds = (if (adminSessionMaxPeriod > 0) adminSessionMaxPeriod else tokenPeriod).coerceAtLeast(60)
    val sessionIdleSeconds = (if (adminSessionIdlePeriod > 0) adminSessionIdlePeriod else 604800L).coerceAtMost(sessionMaxSeconds)

    val isProd: Boolean get() = env.startsWith("production")

    // CH HTTP 接口配置（对齐 NestJS CLICKHOUSE_URL/USER/PASSWORD/DATABASE/DDL_DIR）。
    // url 走 HTTP 接口(默认 8123)；ddlDir 为空时按 cwd 回退到共享 clickhouse 目录。
    data class ClickHouseProps(
        val url: String,
        val user: String,
        val password: String,
        val database: String,
        val ddlDir: String,
    )

    // 字段加密密钥仅 dev 允许回退到提交的公开常量；非 dev 必须显式注入且不得用 dev 常量（对齐 NestJS env.ts:34 dev-gating）
    init {
        val devOnly = env == "development"
        if (!devOnly && (fieldEncryptKey.isBlank() || fieldEncryptKey == DEV_FIELD_ENCRYPT_KEY)) {
            throw IllegalStateException("[env] 非 development 环境必须显式设置 FIELD_ENCRYPT_KEY（不得使用提交的 dev 默认 key）")
        }
    }

    companion object {
        const val DEV_FIELD_ENCRYPT_KEY = "qadmin-dev-field-key"
    }
}
