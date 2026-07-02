package com.qadmin.common

import com.qadmin.modules.system.i18n.I18nCatalog

// 请求级当前语言上下文（ThreadLocal），由 LocaleInterceptor 在 preHandle 写入、afterCompletion 清理
// 对齐 NestJS i18n.ts 的 AsyncLocalStorage：业务异常由 BizErrors.bizError 抛出时按当前 locale 渲染 msg
object LocaleHolder {
    private val holder = ThreadLocal<String?>()

    // 当前请求语言；未设置回退默认语言
    fun get(): String = holder.get() ?: I18nCatalog.DEFAULT_LANG
    fun set(lang: String) = holder.set(lang)
    fun clear() = holder.remove()
}
