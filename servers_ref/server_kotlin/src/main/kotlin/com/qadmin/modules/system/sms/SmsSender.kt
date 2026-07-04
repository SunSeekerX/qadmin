package com.qadmin.modules.system.sms

import com.fasterxml.jackson.databind.ObjectMapper
import org.slf4j.LoggerFactory
import org.springframework.http.MediaType
import org.springframework.stereotype.Component
import org.springframework.web.client.RestClient

// 短信发送结果（对齐 NestJS SmsSendResult）
data class SmsSendResult(val success: Boolean, val error: String? = null)

// 短信发送器（最简实现）。内置渠道：
//   debug —— 仅打印，开发用
//   http  —— 通用 HTTP 网关，POST JSON 到 channel.apiUrl
// aliyun/tencent 的签名算法形态较复杂（见 NestJS sms_sender.ts），Kotlin 暂以「未实现」返回，
// 由后续按需补齐；外部 API 形态不确定，发送失败也会落 sms_log，业务可据 send_status 判断。
@Component
class SmsSender(private val objectMapper: ObjectMapper) {

    private val log = LoggerFactory.getLogger(javaClass)
    private val restClient = RestClient.create()

    // 按渠道编码分发发送（content 已渲染好占位符）
    fun send(channel: SmsChannelEntity, mobile: String, content: String, apiTemplateId: String, params: Map<String, Any?>): SmsSendResult =
        when (channel.code) {
            "debug" -> {
                log.debug("[SMS-DEBUG] -> $mobile: $content")
                SmsSendResult(true)
            }
            "http" -> sendHttp(channel, mobile, content, apiTemplateId, params)
            else -> SmsSendResult(false, "短信渠道[${channel.code}]暂未实现，请使用 debug/http 或扩展 SmsSender")
        }

    // 通用 HTTP 网关：POST JSON {mobile,content,signature,apiKey,apiTemplateId,params}
    private fun sendHttp(channel: SmsChannelEntity, mobile: String, content: String, apiTemplateId: String, params: Map<String, Any?>): SmsSendResult {
        if (channel.apiUrl.isNullOrBlank()) return SmsSendResult(false, "http 渠道未配置网关地址")
        val body = mapOf(
            "mobile" to mobile,
            "content" to content,
            "signature" to channel.signature,
            "apiKey" to channel.apiKey,
            "apiTemplateId" to apiTemplateId,
            "params" to params,
        )
        return try {
            val response = restClient.post()
                .uri(channel.apiUrl!!)
                .contentType(MediaType.APPLICATION_JSON)
                .body(objectMapper.writeValueAsString(body))
                .retrieve()
                .toBodilessEntity()
            if (response.statusCode.is2xxSuccessful) SmsSendResult(true)
            else SmsSendResult(false, "网关返回 ${response.statusCode.value()}")
        } catch (e: Exception) {
            // 外部 API 调用，边界处捕获并落库（错误日志打印完整堆栈）
            log.warn("短信 HTTP 网关发送失败", e)
            SmsSendResult(false, (e.message ?: e.toString()))
        }
    }
}
