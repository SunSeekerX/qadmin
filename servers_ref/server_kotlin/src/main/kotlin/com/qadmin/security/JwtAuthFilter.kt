package com.qadmin.security

import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.AjaxResult
import com.qadmin.common.ApiException
import com.qadmin.common.LocaleHolder
import com.qadmin.common.UserContext
import com.qadmin.modules.system.i18n.BizErrors
import jakarta.servlet.FilterChain
import jakarta.servlet.http.HttpServletRequest
import jakarta.servlet.http.HttpServletResponse
import org.springframework.security.authentication.UsernamePasswordAuthenticationToken
import org.springframework.security.core.context.SecurityContextHolder
import org.springframework.stereotype.Component
import org.springframework.web.filter.OncePerRequestFilter

// JWT 鉴权过滤器（对齐 NestJS JwtAuthGuard + jwt.strategy）：公开路径放行，其余必须带有效 Bearer。
// 校验失败写 HTTP 200 + body.code=401（前端据 body.code 触发重新登录）。请求结束清理 ThreadLocal。
// 本过滤器先于 MVC 拦截器执行，故自行协商一次 locale，保证 AuthValidator 抛出的 bizError 按当前语言渲染。
@Component
class JwtAuthFilter(
    private val publicPaths: PublicPaths,
    private val authValidator: AuthValidator,
    private val localeInterceptor: LocaleInterceptor,
    private val mapper: ObjectMapper,
) : OncePerRequestFilter() {

    override fun doFilterInternal(request: HttpServletRequest, response: HttpServletResponse, chain: FilterChain) {
        if (request.method.equals("OPTIONS", true) || publicPaths.isPublic(request.requestURI)) {
            chain.doFilter(request, response)
            return
        }
        LocaleHolder.set(localeInterceptor.resolve(request))
        try {
            val header = request.getHeader("Authorization")
            if (header == null || !header.startsWith("Bearer ")) {
                writeError(response, BizErrors.bizError("SESSION_EXPIRED"))
                return
            }
            val user = authValidator.validate(header.substring(7))
            UserContext.set(user)
            val auth = UsernamePasswordAuthenticationToken(user.userId, null, emptyList())
            SecurityContextHolder.getContext().authentication = auth
            chain.doFilter(request, response)
        } catch (e: ApiException) {
            writeError(response, e)
        } finally {
            UserContext.clear()
            DataScopeContext.clear()
            SecurityContextHolder.clearContext()
            LocaleHolder.clear()
        }
    }

    // 写鉴权失败响应：body.code 取异常 code（会话类 401），bizCode 非空带 errCode 字段
    private fun writeError(response: HttpServletResponse, e: ApiException) {
        response.status = HttpServletResponse.SC_OK
        response.contentType = "application/json; charset=utf-8"
        response.writer.write(mapper.writeValueAsString(AjaxResult.error(e.message ?: "Fail", e.code, e.bizCode)))
    }
}
