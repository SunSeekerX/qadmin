package com.qadmin.common

// menuIds 等 JSON 数组文本列的极简解析/序列化（DB 存 "[1,2,3]" 串，对外出/入为 Int 数组）。
// 不引 Jackson 依赖，与 TenantPackageService.parseMenuIds 同风格，避免行为分叉。
object Json {
    fun parseIntArray(raw: String?): List<Int> =
        raw?.trim()?.removePrefix("[")?.removeSuffix("]")
            ?.split(",")?.mapNotNull { it.trim().toIntOrNull() }?.filter { it > 0 }
            ?: emptyList()

    fun stringify(ids: List<Int>): String = ids.joinToString(",", "[", "]")
}
