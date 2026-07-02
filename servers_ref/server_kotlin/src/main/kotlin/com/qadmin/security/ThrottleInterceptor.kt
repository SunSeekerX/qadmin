package com.qadmin.security

import com.qadmin.common.ApiException
import com.qadmin.shared.RedisKeys
import jakarta.servlet.http.HttpServletRequest
import jakarta.servlet.http.HttpServletResponse
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Component
import org.springframework.web.servlet.HandlerInterceptor

// 全局限流（对齐 NestJS ThrottlerGuard 60s/6000 per IP）：Redis INCR 计数，首次设 60s TTL，超限拒绝。
@Component
class ThrottleInterceptor(private val redis: StringRedisTemplate) : HandlerInterceptor {
    override fun preHandle(request: HttpServletRequest, response: HttpServletResponse, handler: Any): Boolean {
        if (request.method.equals("OPTIONS", true)) return true
        if (request.requestURI.endsWith("/system/tenant/register") && request.method.equals("POST", true)) {
            return checkLimit(clientIp(request), 5L)
        }
        val ip = clientIp(request)
        return checkLimit(ip, RedisKeys.THROTTLE_LIMIT)
    }

    private fun checkLimit(ip: String, limit: Long): Boolean {
        val key = RedisKeys.throttle(ip)
        val count = redis.opsForValue().increment(key) ?: 1L
        if (count == 1L) redis.expire(key, RedisKeys.TTL_THROTTLE)
        if (count > limit) throw ApiException("请求过于频繁，请稍后再试", 429)
        return true
    }

    private fun clientIp(request: HttpServletRequest): String {
        val xff = request.getHeader("X-Forwarded-For")
        if (!xff.isNullOrBlank()) return xff.split(",")[0].trim()
        val real = request.getHeader("X-Real-IP")
        if (!real.isNullOrBlank()) return real.trim()
        return request.remoteAddr ?: "unknown"
    }
}
