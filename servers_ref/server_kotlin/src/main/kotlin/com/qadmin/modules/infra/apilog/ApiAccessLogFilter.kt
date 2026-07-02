package com.qadmin.modules.infra.apilog

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.UserContext
import com.qadmin.config.AppProps
import jakarta.servlet.FilterChain
import jakarta.servlet.http.HttpServletRequest
import jakarta.servlet.http.HttpServletResponse
import org.slf4j.LoggerFactory
import org.springframework.web.filter.OncePerRequestFilter
import org.springframework.web.util.ContentCachingResponseWrapper
import java.time.LocalDateTime
import java.time.ZoneOffset

// API 访问日志过滤器（对齐 NestJS ApiAccessLogInterceptor）：每个业务请求记一条 api_access_log，
// HTTP 状态码 >=500 额外记一条 api_error_log。热路径，写入用 try-catch 包裹打印堆栈后忽略，绝不影响主流程。
// 用 OncePerRequestFilter + ContentCachingResponseWrapper 读响应体的 code/msg（业务异常经 GlobalExceptionHandler 转成
// HTTP 200 + body.code，不再以异常形式传到过滤器，故从响应体解析业务码，从 HTTP 状态判断是否服务端错误）。
// 由 ApiLogWebConfig.FilterRegistrationBean 注册到 /api-kotlin/* 路径；静态/文档路径在 shouldNotFilter 再兜底排除。
class ApiAccessLogFilter(
    private val apiLogService: ApiLogService,
    private val appProps: AppProps,
    private val mapper: ObjectMapper,
) : OncePerRequestFilter() {

    private val log = LoggerFactory.getLogger(javaClass)

    // 跳过文档/上传等非业务路径（注册时已限定前缀，这里只兜底排除 swagger/api-docs）
    override fun shouldNotFilter(request: HttpServletRequest): Boolean {
        val uri = request.requestURI
        if (!uri.startsWith(appProps.apiPrefix)) return true
        return uri.startsWith("${appProps.apiPrefix}/v3/api-docs") ||
            uri.contains("/swagger") ||
            uri.startsWith("/upload")
    }

    override fun doFilterInternal(request: HttpServletRequest, response: HttpServletResponse, chain: FilterChain) {
        val start = System.nanoTime()
        val wrapped = ContentCachingResponseWrapper(response)
        try {
            chain.doFilter(request, wrapped)
        } finally {
            try {
                record(request, wrapped, start)
            } catch (e: Exception) {
                // 写日志失败绝不影响主流程
                e.printStackTrace()
                log.error("[ApiAccessLog] 记录访问日志失败", e)
            } finally {
                // 必须回写缓存的响应体，否则客户端收不到内容
                wrapped.copyBodyToResponse()
            }
        }
    }

    // 组装并写入 api_access_log，服务端错误(>=500)再写 api_error_log
    private fun record(request: HttpServletRequest, response: ContentCachingResponseWrapper, startNanos: Long) {
        val durationMs = ((System.nanoTime() - startNanos) / 1_000_000L).toInt()
        val userId = UserContext.get()?.userId ?: 0
        val params = paramsSnapshot(request)
        val httpStatus = response.status
        val (resultCode, resultMsg) = parseBody(response)

        val access = ApiAccessLogEntity()
        access.userId = userId
        access.requestMethod = request.method
        access.requestUrl = truncate(request.requestURI, 255)
        access.requestParams = params
        access.userIp = clientIp(request)
        access.userAgent = truncate(request.getHeader("User-Agent") ?: "", 512)
        access.status = httpStatus
        access.resultCode = resultCode
        access.resultMsg = truncate(resultMsg, 512)
        access.duration = durationMs
        access.createTime = LocalDateTime.now(ZoneOffset.UTC)
        apiLogService.addAccessLog(access)

        // 仅服务端异常(HTTP>=500)写错误日志；业务 ApiException 经全局处理为 HTTP 200，属预期不记录
        if (httpStatus >= 500) {
            val error = ApiErrorLogEntity()
            error.userId = userId
            error.requestMethod = request.method
            error.requestUrl = access.requestUrl
            error.requestParams = params
            error.userIp = access.userIp
            error.userAgent = access.userAgent
            error.exceptionName = "ServerError"
            error.exceptionMessage = truncate(resultMsg, 60000)
            error.exceptionStackTrace = ""
            error.processStatus = "0"
            error.createTime = LocalDateTime.now(ZoneOffset.UTC)
            apiLogService.addErrorLog(error)
        }
    }

    // 请求参数快照 {query, params}，对齐 OperationLogAspect 写法，截断防超长
    // 写库前按字段名 denylist 脱敏（密码/第三方密钥不落 request_params），对齐 NestJS log_scrub
    private fun paramsSnapshot(request: HttpServletRequest): String {
        val snapshot = mapOf(
            "query" to com.qadmin.common.LogScrub.scrubQuery(request.queryString ?: ""),
            "params" to com.qadmin.common.LogScrub.scrubParams(
                request.parameterMap.mapValues { (_, v) -> if (v.size == 1) v[0] else v.toList() },
            ),
        )
        return truncate(safeJson(snapshot), 60000)
    }

    // 从响应体解析业务码与消息（AjaxResult JSON：{code,msg,...}）；解析失败按 HTTP 状态兜底
    private fun parseBody(response: ContentCachingResponseWrapper): Pair<Int, String> {
        val bytes = response.contentAsByteArray
        if (bytes.isEmpty()) return response.status to ""
        return try {
            val node = mapper.readTree(bytes)
            val code = node.get("code")?.asInt() ?: response.status
            val msg = node.get("msg")?.asText() ?: ""
            code to msg
        } catch (e: Exception) {
            // 非 JSON 响应（文件流/HTML 等）不解析
            response.status to ""
        }
    }

    private fun safeJson(value: Any?): String = try {
        mapper.writeValueAsString(value)
    } catch (e: Exception) {
        e.printStackTrace()
        "{}"
    }

    private fun truncate(s: String, max: Int): String = if (s.length > max) s.substring(0, max) else s

    // 客户端 IP：X-Forwarded-For 首段 > X-Real-IP > remoteAddr（对齐 ThrottleInterceptor/OperationLogAspect）
    private fun clientIp(request: HttpServletRequest): String {
        val xff = request.getHeader("X-Forwarded-For")
        if (!xff.isNullOrBlank()) return truncate(xff.split(",")[0].trim(), 50)
        val real = request.getHeader("X-Real-IP")
        if (!real.isNullOrBlank()) return truncate(real.trim(), 50)
        return truncate(request.remoteAddr ?: "", 50)
    }
}
