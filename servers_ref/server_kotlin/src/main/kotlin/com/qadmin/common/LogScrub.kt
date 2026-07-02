package com.qadmin.common

import com.fasterxml.jackson.databind.JsonNode
import com.fasterxml.jackson.databind.ObjectMapper
import com.fasterxml.jackson.databind.node.ObjectNode

// 日志脱敏：按字段名 denylist 递归打码请求参数，防密码/第三方密钥写入操作日志、API 访问/错误日志
// 对齐 NestJS log_scrub.ts（命中字段名即整值替换为掩码）
object LogScrub {
    // 命中即认为敏感：密码/密钥/令牌/盐/凭据等
    private val SENSITIVE_FIELD_PATTERN =
        Regex("pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization", RegexOption.IGNORE_CASE)

    private const val MASK = "***"

    // 递归克隆并打码 JsonNode，命中 denylist 的字段整值替换为掩码
    private fun scrubNode(node: JsonNode): JsonNode {
        when {
            node.isObject -> {
                val obj = node as ObjectNode
                val names = obj.fieldNames().asSequence().toList()
                for (name in names) {
                    if (SENSITIVE_FIELD_PATTERN.containsMatchIn(name)) obj.put(name, MASK)
                    else obj.replace(name, scrubNode(obj.get(name)))
                }
            }
            node.isArray -> for (i in 0 until node.size()) (node as com.fasterxml.jackson.databind.node.ArrayNode).set(i, scrubNode(node.get(i)))
        }
        return node
    }

    // 打码 JSON 字符串（body）：解析失败按原样返回（已是系统边界容错）
    fun scrubJson(mapper: ObjectMapper, raw: String): String {
        if (raw.isBlank()) return raw
        return try {
            mapper.writeValueAsString(scrubNode(mapper.readTree(raw)))
        } catch (e: Exception) {
            raw
        }
    }

    // 打码 query 串（a=b&secret=x）：按 key 命中整值替换
    fun scrubQuery(raw: String): String {
        if (raw.isBlank()) return raw
        return raw.split("&").joinToString("&") { pair ->
            val key = pair.substringBefore("=")
            if (SENSITIVE_FIELD_PATTERN.containsMatchIn(key)) "$key=$MASK" else pair
        }
    }

    // 打码 params map（表单/路径参数）：按 key 命中整值替换
    fun scrubParams(params: Map<String, Any?>): Map<String, Any?> =
        params.mapValues { (key, value) -> if (SENSITIVE_FIELD_PATTERN.containsMatchIn(key)) MASK else value }
}
