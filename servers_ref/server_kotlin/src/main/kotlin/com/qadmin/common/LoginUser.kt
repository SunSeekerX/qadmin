package com.qadmin.common

// 当前登录用户上下文（JWT 过滤器解析后写入 ThreadLocal，控制器/服务按需读取）
// 对齐 NestJS 的 request.user：JWT 校验通过后用 DB 真实 tenantId 重绑，不信任 payload
data class LoginUser(
    val userId: Int,
    val tenantId: Int,
    val sessionId: String?,
    val token: String,
    val userName: String = "",
    val idleExpireAt: Long = 0,
    val maxExpireAt: Long = 0,
    val idleSeconds: Long = 0,
)

object UserContext {
    private val holder = ThreadLocal<LoginUser?>()

    fun set(user: LoginUser) = holder.set(user)
    fun get(): LoginUser? = holder.get()
    fun require(): LoginUser = holder.get() ?: throw ApiException("登录状态已过期", 401)
    fun userId(): Int = require().userId
    fun clear() = holder.remove()
}
