package com.qadmin.modules.system.i18n

// i18n 语言目录与纯函数（对标 NestJS common/i18n/locales.ts + i18n.ts）
// 无表，文案以 Kotlin 常量 Map 承载。新增语言：加一个 key 到 catalogs；新增文案：各语言都补同一 key。

object I18nCatalog {

    // 默认/兜底语言
    const val DEFAULT_LANG = "zh-CN"

    // 语言目录，等价芋道 message_xxx.properties，与 NestJS locales.ts 逐 key 对齐
    val catalogs: Map<String, Map<String, String>> = mapOf(
        "zh-CN" to mapOf(
            "common.success" to "操作成功",
            "common.fail" to "操作失败",
            "common.unauthorized" to "登录状态已过期",
            "common.forbidden" to "暂无权限访问，请联系管理员",
            "common.not_found" to "请求的资源不存在",
            "user.not_exist" to "用户不存在",
            "user.password_error" to "用户名或密码错误",
            "user.disabled" to "账号已被停用",
            "captcha.error" to "验证码错误",
            "user.info_changed" to "用户信息已被修改",
            "user.not_exist_or_deleted" to "用户不存在或已被删除",
            "tenant.not_exist" to "租户不存在",
            "tenant.disabled" to "租户【{name}】已被停用",
            "tenant.expired" to "租户【{name}】已过期",
            "tenant.missing" to "租户标识缺失，请选择租户后登录",
            "tenant.changed" to "租户信息已变更，请重新登录",
            "common.validation_failed" to "请求参数校验失败",
            "validation.isNotEmpty" to "{property} 不能为空",
            "validation.isString" to "{property} 必须是字符串",
            "validation.isNumber" to "{property} 必须是数字",
            "validation.isInt" to "{property} 必须是整数",
            "validation.isBoolean" to "{property} 必须是布尔值",
            "validation.isArray" to "{property} 必须是数组",
            "validation.isObject" to "{property} 必须是对象",
            "validation.isEmail" to "{property} 必须是合法邮箱",
            "validation.isEnum" to "{property} 取值不在允许范围",
            "validation.min" to "{property} 小于允许的最小值",
            "validation.max" to "{property} 超过允许的最大值",
            "validation.minLength" to "{property} 长度不足",
            "validation.maxLength" to "{property} 长度超出限制",
            "validation.matches" to "{property} 格式不正确",
        ),
        "en-US" to mapOf(
            "common.success" to "Success",
            "common.fail" to "Operation failed",
            "common.unauthorized" to "Login expired",
            "common.forbidden" to "No permission, please contact admin",
            "common.not_found" to "Resource not found",
            "user.not_exist" to "User not found",
            "user.password_error" to "Wrong username or password",
            "user.disabled" to "Account disabled",
            "captcha.error" to "Captcha error",
            "user.info_changed" to "User info has been changed",
            "user.not_exist_or_deleted" to "User not found or deleted",
            "tenant.not_exist" to "Tenant not found",
            "tenant.disabled" to "Tenant [{name}] disabled",
            "tenant.expired" to "Tenant [{name}] expired",
            "tenant.missing" to "Tenant identifier missing, please select a tenant to log in",
            "tenant.changed" to "Tenant changed, please log in again",
            "common.validation_failed" to "Validation failed",
            "validation.isNotEmpty" to "{property} should not be empty",
            "validation.isString" to "{property} must be a string",
            "validation.isNumber" to "{property} must be a number",
            "validation.isInt" to "{property} must be an integer",
            "validation.isBoolean" to "{property} must be a boolean",
            "validation.isArray" to "{property} must be an array",
            "validation.isObject" to "{property} must be an object",
            "validation.isEmail" to "{property} must be a valid email",
            "validation.isEnum" to "{property} is not a valid value",
            "validation.min" to "{property} is less than the minimum",
            "validation.max" to "{property} exceeds the maximum",
            "validation.minLength" to "{property} is too short",
            "validation.maxLength" to "{property} is too long",
            "validation.matches" to "{property} format is invalid",
        ),
    )

    // 支持的语言列表
    fun supportedLangs(): List<String> = catalogs.keys.toList()

    // 取整个语言包（前端 i18n 拉取用），缺失回退默认语言
    fun getCatalog(lang: String): Map<String, String> =
        catalogs[lang] ?: catalogs[DEFAULT_LANG] ?: emptyMap()

    // 翻译：按指定语言查目录，缺失回退默认语言、再回退 key 本身；支持 {name} 占位
    fun translate(key: String, lang: String = DEFAULT_LANG, args: Map<String, Any>? = null): String {
        val text = catalogs[lang]?.get(key) ?: catalogs[DEFAULT_LANG]?.get(key) ?: key
        if (args == null) return text
        // 替换 {name} 占位符，缺参时保留原样
        return Regex("\\{(\\w+)}").replace(text) { match ->
            val name = match.groupValues[1]
            args[name]?.toString() ?: "{$name}"
        }
    }

    // 解析 Accept-Language：取首个语言标签，精确命中优先，再按前缀宽松匹配，否则默认
    fun parseLang(header: String?): String {
        val first = header?.split(",")?.firstOrNull()?.trim()
        if (first.isNullOrEmpty()) return DEFAULT_LANG
        if (catalogs.containsKey(first)) return first
        val prefix = first.split("-").first()
        return catalogs.keys.find { it.startsWith(prefix) } ?: DEFAULT_LANG
    }
}
