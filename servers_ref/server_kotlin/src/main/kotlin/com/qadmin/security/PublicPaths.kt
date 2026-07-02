package com.qadmin.security

import com.qadmin.config.AppProps
import org.springframework.stereotype.Component
import org.springframework.util.AntPathMatcher

// 公开路径白名单（对齐 NestJS @Public 端点 + Go middleware.Public）：登录/验证码/登出/健康/文档/静态。
@Component
class PublicPaths(appProps: AppProps) {
    private val matcher = AntPathMatcher()
    private val prefix = appProps.apiPrefix
    private val patterns = listOf(
        "$prefix/login",
        "$prefix/captchaImage",
        "$prefix/check-captcha-required",
        "$prefix/logout",
        "$prefix/",
        "/",
        "$prefix/swagger-ui/**",
        "$prefix/swagger-ui.html",
        "$prefix/v3/api-docs/**",
        "/upload/**",
        "/favicon.ico",
        "/ws",                              // WebSocket 握手（裸路径）
        "$prefix/system/i18n/**",           // 国际化语言包（游客可拉）
        "$prefix/system/tenant/simple-list",
        "$prefix/system/tenant/get-id-by-website",
        "$prefix/system/tenant/get-id-by-name",
        "$prefix/system/tenant/register",
        "$prefix/system/social/authorize-url", // 社交登录授权地址（游客，OAuth 第一步）
        "$prefix/system/social/login",         // 社交登录（游客，OAuth 第二步；已绑定则签发 JWT）
        "$prefix/nav/data",                 // 导航页聚合数据（游客）
        "$prefix/isay/public",              // 随言公开列表（游客）
        "$prefix/monitor/diag/**",          // AI 诊断公开通道（持 x-diag-key 免登录，env 关时端点内部 404）
        "$prefix/proxy/stress-test/stream/**", // 代理压测 SSE 实时进度（ticket 认证，无需 JWT）
    )

    fun isPublic(uri: String): Boolean = patterns.any { matcher.match(it, uri) }
}
