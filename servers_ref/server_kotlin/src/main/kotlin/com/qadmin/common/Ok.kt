package com.qadmin.common

// 纯成功返回哨兵（对齐 NestJS「controller return null → {code,msg}」）。
// controller 无 data 的成功端点 return Ok.success()；ResponseWrapAdvice 见到含 code 的 Map 直接透传不二次包装。
// 必须用此代替裸 return null——Spring 对返回 null 的方法会跳过 ResponseBodyAdvice、写空 body（前端拿到 ""）。
object Ok {
    fun success(): LinkedHashMap<String, Any?> {
        val m = LinkedHashMap<String, Any?>()
        m["code"] = 200
        m["msg"] = "Ok"
        return m
    }
}
