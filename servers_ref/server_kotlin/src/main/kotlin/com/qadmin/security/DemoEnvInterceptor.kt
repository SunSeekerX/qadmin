package com.qadmin.security

import com.qadmin.common.ApiException
import com.qadmin.config.AppProps
import jakarta.servlet.http.HttpServletRequest
import jakarta.servlet.http.HttpServletResponse
import org.springframework.stereotype.Component
import org.springframework.web.servlet.HandlerInterceptor

// 演示环境拦截（对齐 NestJS DemoEnvironmentGuard）：isDemoEnv 时拦截非 GET 写操作（公开路径除外）。
@Component
class DemoEnvInterceptor(
    private val appProps: AppProps,
    private val publicPaths: PublicPaths,
) : HandlerInterceptor {
    override fun preHandle(request: HttpServletRequest, response: HttpServletResponse, handler: Any): Boolean {
        if (!appProps.isDemoEnv) return true
        val method = request.method.uppercase()
        if (method == "GET" || method == "OPTIONS" || method == "HEAD") return true
        if (method == "POST" && request.requestURI == "${appProps.apiPrefix}/session/heartbeat") return true
        if (publicPaths.isPublic(request.requestURI)) return true
        throw ApiException("演示环境，不允许操作", 500)
    }
}
