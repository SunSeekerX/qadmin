package com.qadmin.security

// 数据权限 SQL 片段上下文（由 DataScopeAspect 写入，list 查询读取拼进 WHERE）。
// 请求结束在 JwtAuthFilter 的 finally 清理。
object DataScopeContext {
    private val holder = ThreadLocal<String?>()
    fun set(sql: String?) = holder.set(sql)
    fun get(): String? = holder.get()
    fun clear() = holder.remove()
}
