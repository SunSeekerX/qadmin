package com.qadmin.common

// 业务异常，对齐 NestJS ApiException 语义：
// errCode==401 → 鉴权类，HTTP 200 + body.code=401（前端据 body.code 触发重新登录）
// errCode==500/null → 业务类，HTTP 200 + body.code=500（前端据 body.code 弹错误提示）
// 其它(403/400/429 等) → body.code=errCode 本身（按 HTTP 语义透传，前端据 body.code 判断）
// bizCode = 对外语言无关语义码（序列化到信封 errCode 字段，客户端可 key off），仅 BizErrors.bizError 抛出时携带；null=无语义码
class ApiException(message: String, errCode: Int? = null, val bizCode: String? = null) : RuntimeException(message) {
    val code: Int = if (errCode != null && errCode == 401) 401 else (errCode ?: 500)
}
