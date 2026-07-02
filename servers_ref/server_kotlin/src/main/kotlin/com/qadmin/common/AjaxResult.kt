package com.qadmin.common

// 统一响应封装，对齐 NestJS AjaxResult.success(data)：data 一律嵌套在 data 字段下（非平铺）。
// NestJS ReponseTransformInterceptor 对所有非 @Keep 返回走 AjaxResult.success(data)，构造是 this.data=data（嵌套）。
// 活体验证(2026-07-01) login/getInfo/list 均为 { code,msg,data:{...} }。data==null/Unit 时省略 data 字段。
// 失败 = { code, msg }
class AjaxResult private constructor() {

    companion object {
        fun success(data: Any?, msg: String = "Ok"): LinkedHashMap<String, Any?> {
            val m = LinkedHashMap<String, Any?>()
            m["code"] = 200
            m["msg"] = msg
            when (data) {
                null, is Unit -> {}
                is DataObj<*> -> if (data.value != null) m["data"] = data.value
                else -> m["data"] = data
            }
            return m
        }

        fun error(msg: String = "Fail", code: Int = 500): LinkedHashMap<String, Any?> {
            val m = LinkedHashMap<String, Any?>()
            m["code"] = code
            m["msg"] = msg
            return m
        }

        // 错误响应 + 语言无关语义码字段（i18n 契约 4.3）：bizCode 非空时在根层加 errCode=语义码
        // 成功响应永不带 errCode；无语义码的 literal 异常传 null 走上面两参重载
        fun error(msg: String, code: Int, bizCode: String?): LinkedHashMap<String, Any?> {
            val m = error(msg, code)
            if (!bizCode.isNullOrEmpty()) m["errCode"] = bizCode
            return m
        }

        // 分页：{rows,total} 交给 success 嵌套到 data → { code,msg,data:{rows,total} }（对齐 NestJS）
        fun page(rows: Any?, total: Long): DataObj<Map<String, Any?>> =
            DataObj(linkedMapOf("rows" to rows, "total" to total))
    }
}

// 显式包到 data 字段（对齐 NestJS DataObj.create）：前端按 response.data 读取
class DataObj<T>(val value: T) {
    companion object {
        fun <T> create(value: T) = DataObj(value)
    }
}
