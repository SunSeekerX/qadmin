package com.qadmin.security

import com.qadmin.common.LocaleHolder
import com.qadmin.config.AppProps
import com.qadmin.modules.system.i18n.I18nCatalog
import jakarta.servlet.http.HttpServletRequest
import jakarta.servlet.http.HttpServletResponse
import org.springframework.stereotype.Component
import org.springframework.web.servlet.HandlerInterceptor

// 请求级 locale 解析（i18n 契约 4.5）：preHandle 协商语言写 LocaleHolder，afterCompletion 清理
// 解析顺序：i18n-force-lang（强制，优先级最高）> x-lang 头 / ?lang > Accept-Language 首标签 > 默认；匹配 精确→前缀→默认
// i18n-enabled=false → 直接用默认语言（不看请求头，大陆专用部署）
// 放在鉴权拦截器前，保证权限/数据权限异常也能按当前 locale 渲染（JWT 过滤器内单独设一次，覆盖鉴权阶段）
@Component
class LocaleInterceptor(private val appProps: AppProps) : HandlerInterceptor {

    override fun preHandle(request: HttpServletRequest, response: HttpServletResponse, handler: Any): Boolean {
        LocaleHolder.set(resolve(request))
        return true
    }

    override fun afterCompletion(request: HttpServletRequest, response: HttpServletResponse, handler: Any, ex: Exception?) {
        LocaleHolder.clear()
    }

    // 协商当前请求语言，逻辑对齐 Java LocaleInterceptor
    fun resolve(request: HttpServletRequest): String {
        val defaultLang = appProps.i18nDefaultLang
        // 强制语言：优先级最高，即使 enabled 也锁定
        val force = appProps.i18nForceLang
        if (force.isNotBlank()) return match(force.trim(), defaultLang)
        // 关闭协商：永远用默认语言
        if (!appProps.i18nEnabled) return defaultLang
        // 1) 显式 x-lang 头 / ?lang
        val explicit = request.getHeader("x-lang")?.takeIf { it.isNotBlank() } ?: request.getParameter("lang")?.takeIf { it.isNotBlank() }
        if (explicit != null) return match(explicit.trim(), defaultLang)
        // 2) Accept-Language 首标签
        val first = request.getHeader("Accept-Language")?.split(",")?.firstOrNull()?.trim()
        if (!first.isNullOrEmpty()) return match(first, defaultLang)
        // 3) 默认
        return defaultLang
    }

    // 匹配：精确命中 → 语言前缀宽松匹配（zh-CN→zh→zh-*）→ 默认
    private fun match(tag: String, defaultLang: String): String {
        val supported = I18nCatalog.supportedLangs()
        if (supported.contains(tag)) return tag
        val prefix = tag.split("-").first()
        return supported.find { it.startsWith(prefix) } ?: defaultLang
    }
}
