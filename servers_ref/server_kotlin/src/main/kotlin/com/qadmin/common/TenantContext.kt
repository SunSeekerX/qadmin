package com.qadmin.common

// 请求默认使用登录用户的真实租户；后台任务在线程内显式指定租户或忽略过滤。
object TenantContext {
    private data class Scope(val tenantId: Int?, val ignore: Boolean)
    private val holder = ThreadLocal<Scope?>()

    fun getTenantId(): Int? = holder.get()?.tenantId ?: UserContext.get()?.tenantId
    fun requireTenantId(): Int = getTenantId() ?: throw ApiException("租户上下文不存在", 403)
    fun isIgnore(): Boolean = holder.get()?.ignore == true

    fun <T> runWithTenant(tenantId: Int, fn: () -> T): T = run(Scope(tenantId, false), fn)
    fun <T> runIgnore(fn: () -> T): T = run(Scope(getTenantId(), true), fn)

    private fun <T> run(scope: Scope, fn: () -> T): T {
        val previous = holder.get()
        holder.set(scope)
        try { return fn() }
        finally { if (previous == null) holder.remove() else holder.set(previous) }
    }
}
