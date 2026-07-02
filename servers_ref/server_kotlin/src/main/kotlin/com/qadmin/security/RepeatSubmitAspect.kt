package com.qadmin.security

import com.qadmin.common.ApiException
import com.qadmin.common.RepeatSubmit
import com.qadmin.common.UserContext
import com.qadmin.shared.RedisKeys
import org.aspectj.lang.JoinPoint
import org.aspectj.lang.annotation.Aspect
import org.aspectj.lang.annotation.Before
import org.springframework.core.annotation.Order
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Component
import org.springframework.web.context.request.RequestContextHolder
import org.springframework.web.context.request.ServletRequestAttributes
import java.time.Duration

// 防重复提交（对齐 NestJS RepeatSubmitGuard）：仅当「同用户+方法+URI+请求内容」在 interval 秒内重复才拒绝。
// key 含入参内容哈希（对齐 NestJS 比对 body+params+query）：不同内容的连续请求放行，避免误伤顺序不同的创建。
@Aspect
@Component
@Order(2)
class RepeatSubmitAspect(private val redis: StringRedisTemplate) {

    @Before("@annotation(rs)")
    fun check(jp: JoinPoint, rs: RepeatSubmit) {
        val uid = UserContext.require().userId
        val req = (RequestContextHolder.getRequestAttributes() as ServletRequestAttributes).request
        // 入参（body 已绑定为方法参数）+ query 参与去重，等价 NestJS 比对 body+params+query
        val payload = jp.args.joinToString("|") { it?.toString() ?: "null" } + "|" + (req.queryString ?: "")
        val key = RedisKeys.adminRepeatSubmit("$uid:${req.method}:${req.requestURI}:${payload.hashCode()}")
        val ok = redis.opsForValue().setIfAbsent(key, "1", Duration.ofSeconds(rs.interval.toLong()))
        if (ok != true) throw ApiException(rs.message, 500)
    }
}
