package com.qadmin.security

import jakarta.servlet.FilterChain
import jakarta.servlet.http.HttpServletRequest
import jakarta.servlet.http.HttpServletResponse
import org.springframework.core.Ordered
import org.springframework.core.annotation.Order
import org.springframework.stereotype.Component
import org.springframework.web.filter.OncePerRequestFilter
import org.springframework.web.util.ContentCachingRequestWrapper

// 缓存写操作请求体，供 OperationLogAspect 在控制器执行后读取 JSON body 记入 operParam。
// 仅包裹非 multipart 的写方法；HIGHEST_PRECEDENCE 最先执行以便后续都能读到缓存。
@Component
@Order(Ordered.HIGHEST_PRECEDENCE)
class RequestCachingFilter : OncePerRequestFilter() {
    private val writeMethods = setOf("POST", "PUT", "DELETE", "PATCH")

    override fun doFilterInternal(request: HttpServletRequest, response: HttpServletResponse, chain: FilterChain) {
        val ct = request.contentType ?: ""
        if (request.method.uppercase() in writeMethods && !ct.startsWith("multipart/")) {
            chain.doFilter(ContentCachingRequestWrapper(request), response)
        } else {
            chain.doFilter(request, response)
        }
    }
}
