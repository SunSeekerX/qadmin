package com.qadmin.modules.monitor.log

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.Log
import com.qadmin.common.UserContext
import com.qadmin.shared.RedisKeys
import org.aspectj.lang.ProceedingJoinPoint
import org.aspectj.lang.annotation.Around
import org.aspectj.lang.annotation.Aspect
import org.aspectj.lang.reflect.MethodSignature
import org.slf4j.LoggerFactory
import org.springframework.core.annotation.Order
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Component
import org.springframework.web.context.request.RequestContextHolder
import org.springframework.web.context.request.ServletRequestAttributes
import java.time.LocalDateTime
import java.time.ZoneOffset

// 操作日志切面（对齐 NestJS OperationLogInterceptor、Go OperationLog 中间件）
// @Around 执行被 @Log 标注的方法，成功/异常后写一条 oper_log；业务异常记录后原样抛出。
// @Order(10) 低于 PermissionAspect(1)/RepeatSubmitAspect(2)：权限/防重被拒时 around 不触发不记录，
// 与 Go(perm 在 opLog 前 abort)/NestJS(Guard 先于 Interceptor)一致；仅记录通过校验后方法体内的成功/异常。
@Aspect
@Component
@Order(10)
class OperationLogAspect(
    private val logService: LogService,
    private val redis: StringRedisTemplate,
    private val mapper: ObjectMapper,
) {
    private val log = LoggerFactory.getLogger(javaClass)

    @Around("@annotation(logAnno)")
    fun around(joinPoint: ProceedingJoinPoint, logAnno: Log): Any? {
        var result: Any? = null
        var thrown: Throwable? = null
        try {
            result = joinPoint.proceed()
            return result
        } catch (e: Throwable) {
            thrown = e
            throw e
        } finally {
            try {
                record(joinPoint, logAnno, result, thrown)
            } catch (e: Exception) {
                log.error("[OperationLog] 写操作日志失败", e)
            }
        }
    }

    // 组装并写入 oper_log
    private fun record(joinPoint: ProceedingJoinPoint, logAnno: Log, result: Any?, thrown: Throwable?) {
        val attrs = RequestContextHolder.getRequestAttributes() as? ServletRequestAttributes ?: return
        val request = attrs.request
        val user = UserContext.get() ?: return

        val signature = joinPoint.signature as MethodSignature
        val entity = OperLogEntity()
        entity.title = logAnno.title
        entity.businessType = logAnno.businessType
        entity.method = "${signature.declaringType.simpleName}.${signature.name}()"
        entity.requestMethod = request.method
        entity.operatorType = "1"
        entity.operUrl = request.requestURI
        entity.operIp = clientIp(request)
        entity.operName = redis.opsForValue().get(RedisKeys.adminName(user.userId)) ?: user.userName
        entity.deptName = redis.opsForValue().get(RedisKeys.adminDeptName(user.userId)) ?: ""

        // 请求参数快照：{query, params(表单/路径), body(JSON)}，对齐 NestJS {params, query, body}
        if (logAnno.saveRequestData) {
            val cached = org.springframework.web.util.WebUtils.getNativeRequest(
                request, org.springframework.web.util.ContentCachingRequestWrapper::class.java,
            )
            val body = cached?.contentAsByteArray?.takeIf { it.isNotEmpty() }?.let { String(it, Charsets.UTF_8) }
            // 写库前按字段名 denylist 脱敏（密码/第三方密钥不落 oper_param），对齐 NestJS log_scrub
            val snapshot = mapOf(
                "query" to com.qadmin.common.LogScrub.scrubQuery(request.queryString ?: ""),
                "params" to com.qadmin.common.LogScrub.scrubParams(
                    request.parameterMap.mapValues { (_, v) -> if (v.size == 1) v[0] else v.toList() },
                ),
                "body" to com.qadmin.common.LogScrub.scrubJson(mapper, body ?: ""),
            )
            entity.operParam = truncate(safeJson(snapshot), 2000)
        }

        // 状态：成功=返回 AjaxResult/Map 的 code==200 且无异常；@Keep(导出流)无返回体视为成功
        val code = resultCode(result)
        if (thrown == null && (code == null || code == 200)) {
            entity.status = 0
        } else {
            entity.status = 1
            entity.errorMsg = truncate(thrown?.message ?: resultMsg(result) ?: "", 2000)
        }

        if (logAnno.saveResponseData && result != null) {
            entity.jsonResult = truncate(safeJson(result), 2000)
        }

        entity.operTime = LocalDateTime.now(ZoneOffset.UTC)
        logService.addOperLog(entity)
    }

    // 取返回结果的 code（AjaxResult 是 LinkedHashMap）
    private fun resultCode(result: Any?): Int? =
        ((result as? Map<*, *>)?.get("code") as? Number)?.toInt()

    // 取返回结果的 msg
    private fun resultMsg(result: Any?): String? =
        (result as? Map<*, *>)?.get("msg")?.toString()

    private fun safeJson(value: Any?): String = try {
        mapper.writeValueAsString(value)
    } catch (e: Exception) {
        log.warn("[OperationLog] 序列化失败")
        e.printStackTrace()
        "{}"
    }

    private fun truncate(s: String, max: Int): String = if (s.length > max) s.substring(0, max) else s

    // 客户端 IP：优先 X-Forwarded-For 首段，其次 X-Real-IP，最后 remoteAddr
    private fun clientIp(request: jakarta.servlet.http.HttpServletRequest): String {
        val forwarded = request.getHeader("X-Forwarded-For")
        if (!forwarded.isNullOrBlank()) return forwarded.split(",")[0].trim()
        val real = request.getHeader("X-Real-IP")
        if (!real.isNullOrBlank()) return real.trim()
        return request.remoteAddr ?: ""
    }
}
