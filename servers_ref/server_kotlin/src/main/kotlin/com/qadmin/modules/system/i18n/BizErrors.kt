package com.qadmin.modules.system.i18n

import com.qadmin.common.ApiException
import com.qadmin.common.LocaleHolder

// 统一业务错误码注册表（对齐 NestJS common/i18n/error_code.ts）
// REGISTRY 的 key = 对外语义错误码（写入信封 errCode 字段，语言无关，客户端可 key off 它）
// Def.key = i18n catalog key（按当前请求语言渲染 msg，见 I18nCatalog）
// Def.status = 传给 ApiException 的状态码：500=默认(HTTP200/body code 500)；401=会话失效(body code 401，前端触发重新登录)；其余按 HTTP 语义
//
// [人工决策-2026-06-14 18:09:40] i18n 错误码路线对齐 NestJS：信封 errCode=语义码，注册表映射语义码→catalog key+status
object BizErrors {

    // 错误码定义：catalog key + 状态码
    private data class Def(val key: String, val status: Int)

    // 注册新错误码：加一行，并在 I18nCatalog 各语言包补齐 key
    private val REGISTRY: Map<String, Def> = linkedMapOf(
        // 登录流程（默认状态码：HTTP200 / body code 500）
        "CAPTCHA_ERROR" to Def("captcha.error", 500),
        "USER_PASSWORD_ERROR" to Def("user.password_error", 500),
        "TENANT_MISSING" to Def("tenant.missing", 500),
        // 会话/令牌校验失败（body code 401，前端触发重新登录）
        "SESSION_EXPIRED" to Def("common.unauthorized", 401),
        "USER_INFO_CHANGED" to Def("user.info_changed", 401),
        "USER_NOT_EXIST" to Def("user.not_exist_or_deleted", 401),
        "USER_DISABLED" to Def("user.disabled", 401),
        "TENANT_CHANGED" to Def("tenant.changed", 401),
        // 通用
        "FORBIDDEN" to Def("common.forbidden", 403),
        "NOT_FOUND" to Def("common.not_found", 500),
        "VALIDATION_FAILED" to Def("common.validation_failed", 400),
        // 租户校验失败（HTTP 403 + body code 403；disabled/expired 文案带 {name} 占位）
        "TENANT_NOT_EXIST" to Def("tenant.not_exist", 403),
        "TENANT_DISABLED" to Def("tenant.disabled", 403),
        "TENANT_EXPIRED" to Def("tenant.expired", 403),
    )

    // 抛业务异常：errCode = 对外语义码，msg 按当前请求语言渲染（对齐 NestJS bizError）
    fun bizError(code: String, args: Map<String, Any>? = null): ApiException {
        val def = REGISTRY[code] ?: throw IllegalArgumentException("未注册的业务错误码: $code")
        val msg = I18nCatalog.translate(def.key, LocaleHolder.get(), args)
        return ApiException(msg, def.status, code)
    }
}
