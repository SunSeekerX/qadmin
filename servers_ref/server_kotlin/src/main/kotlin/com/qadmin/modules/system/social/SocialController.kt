package com.qadmin.modules.system.social

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Log
import com.qadmin.common.Public
import com.qadmin.common.RequiresPermissions
import com.qadmin.common.UserContext
import com.qadmin.modules.login.AuthService
import com.qadmin.modules.login.UserAgentParser
import jakarta.servlet.http.HttpServletRequest
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// 社交登录控制器（对齐 NestJS SocialController）。前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。
// 路由与前端 http_api.js 逐一对齐：client/list、client/{id}、client(POST/PUT)、client/{ids}(DELETE)、my-binds、unbind/{type}。
@RestController
@RequestMapping("/system/social")
class SocialController(
    private val socialService: SocialService,
    private val authService: AuthService,
) {

    // 获取授权跳转地址（公开；OAuth 授权第一步，已在 PublicPaths 白名单）
    @Public
    @GetMapping("/authorize-url")
    fun authorizeUrl(
        @RequestParam("type") type: String,
        @RequestParam("redirectUri") redirectUri: String,
        @RequestParam(value = "state", required = false) state: String?,
    ): Any? = DataObj.create(socialService.buildAuthorizeUrl(type, redirectUri, state))

    // 社交登录（未绑定返回 bound:false，前端引导账号密码绑定）
    // 已绑定：签发真实 JWT（对齐 NestJS issueTokenForSocial → {token}）
    @Public
    @PostMapping("/login")
    fun login(@RequestBody dto: SocialLoginDto, request: HttpServletRequest): Any? {
        val type = dto.type ?: throw com.qadmin.common.ApiException("平台类型不能为空")
        val code = dto.code ?: throw com.qadmin.common.ApiException("授权码不能为空")
        val redirectUri = dto.redirectUri ?: throw com.qadmin.common.ApiException("回调地址不能为空")
        val userId = socialService.resolveLoginUser(type, code, redirectUri)
        if (userId == null) return DataObj.create(mapOf("bound" to false))
        val ip = UserAgentParser.clientIp(request)
        val userAgent = request.getHeader("User-Agent")
        val token = authService.issueTokenForUser(userId, ip, userAgent)
        return mapOf("token" to token)
    }

    // 绑定第三方账号到当前用户
    @PostMapping("/bind")
    @Log(title = "社交账号绑定", businessType = BusinessType.GRANT)
    fun bind(@RequestBody dto: SocialBindDto): Any? {
        val type = dto.type ?: throw com.qadmin.common.ApiException("平台类型不能为空")
        val code = dto.code ?: throw com.qadmin.common.ApiException("授权码不能为空")
        val redirectUri = dto.redirectUri ?: throw com.qadmin.common.ApiException("回调地址不能为空")
        socialService.bind(UserContext.require().userId, type, code, redirectUri)
        return com.qadmin.common.Ok.success()
    }

    // 解绑第三方账号（按 user_id + type）
    @DeleteMapping("/unbind/{type}")
    fun unbind(@PathVariable type: String): Any? {
        socialService.unbind(UserContext.require().userId, type)
        return com.qadmin.common.Ok.success()
    }

    // 我的社交绑定列表
    @GetMapping("/my-binds")
    fun myBinds(): Any? = DataObj.create(socialService.myBinds(UserContext.require().userId))

    // ========== 客户端配置 ==========

    // 分页查询客户端
    @GetMapping("/client/list")
    @RequiresPermissions(["system:social-client:query"])
    fun clientList(@ModelAttribute query: SocialClientListDto): Any? {
        val (rows, total) = socialService.clientList(query)
        return AjaxResult.page(rows, total)
    }

    // 客户端详情
    @GetMapping("/client/{id}")
    @RequiresPermissions(["system:social-client:query"])
    fun clientDetail(@PathVariable id: Int): Any? = DataObj.create(socialService.findClientById(id))

    // 新增客户端
    @PostMapping("/client")
    @RequiresPermissions(["system:social-client:add"])
    @Log(title = "社交客户端", businessType = BusinessType.INSERT)
    fun addClient(@RequestBody client: SocialClientEntity): Any? {
        socialService.addClient(client)
        return com.qadmin.common.Ok.success()
    }

    // 编辑客户端
    @PutMapping("/client")
    @RequiresPermissions(["system:social-client:edit"])
    @Log(title = "社交客户端", businessType = BusinessType.UPDATE)
    fun updateClient(@RequestBody client: SocialClientEntity): Any? {
        socialService.updateClient(client)
        return com.qadmin.common.Ok.success()
    }

    // 删除客户端（批量，物理删除）
    @DeleteMapping("/client/{ids}")
    @RequiresPermissions(["system:social-client:remove"])
    @Log(title = "社交客户端", businessType = BusinessType.DELETE)
    fun deleteClient(@PathVariable ids: String): Any? {
        socialService.deleteClient(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }
}
