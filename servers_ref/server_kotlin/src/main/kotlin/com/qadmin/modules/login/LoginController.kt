package com.qadmin.modules.login

import com.qadmin.common.DataObj
import com.qadmin.common.Public
import com.qadmin.common.UserContext
import jakarta.servlet.http.HttpServletRequest
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RestController

// 登录与鉴权端点（对齐 routes.go 66-79）。前缀 /api-kotlin 由 WebConfig 自动加。
// 公开：login/captchaImage/check-captcha-required/logout；需登录：getInfo/getRouters。
@RestController
@RequestMapping
class LoginController(private val authService: AuthService) {

    // 登录请求体（兼容 username/userName）
    data class LoginReq(
        val username: String? = null,
        val userName: String? = null,
        val password: String? = null,
        val uuid: String? = null,
        val code: String? = null,
    )

    @Public
    @PostMapping("/login")
    fun login(@RequestBody req: LoginReq, request: HttpServletRequest): Any {
        val name = (req.username ?: req.userName ?: "").trim()
        val ip = UserAgentParser.clientIp(request)
        val userAgent = request.getHeader("User-Agent")
        val token = authService.login(name, req.password ?: "", req.uuid, req.code, ip, userAgent)
        return mapOf("token" to token)
    }

    @Public
    @GetMapping("/captchaImage")
    fun captchaImage(): Any = authService.captchaImage()

    @Public
    @GetMapping("/check-captcha-required")
    fun checkCaptchaRequired(request: HttpServletRequest): Any {
        val ip = UserAgentParser.clientIp(request)
        return mapOf("captchaRequired" to authService.captchaRequired(ip))
    }

    @Public
    @PostMapping("/logout")
    fun logout(request: HttpServletRequest): Any? {
        val header = request.getHeader("Authorization")
        if (header != null && header.startsWith("Bearer ")) {
            authService.logout(header.substring(7))
        }
        return com.qadmin.common.Ok.success()
    }

    @PostMapping("/session/heartbeat")
    fun heartbeat(): Any {
        val user = UserContext.require()
        return DataObj.create(mapOf("idleExpireAt" to user.idleExpireAt, "maxExpireAt" to user.maxExpireAt))
    }

    @GetMapping("/getInfo")
    fun getInfo(): Any = authService.getInfo(UserContext.require().userId)

    @GetMapping("/getRouters")
    fun getRouters(): Any = DataObj.create(authService.getRouters(UserContext.require().userId))
}
