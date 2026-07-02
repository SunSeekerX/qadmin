package com.qadmin.modules.system.sms

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.fasterxml.jackson.databind.ObjectMapper
import com.qadmin.common.ApiException
import org.springframework.stereotype.Service
import java.time.LocalDateTime
import java.time.ZoneOffset

// 短信服务（对齐 NestJS SmsService）。渠道/模板 CRUD + 日志分页 + 按模板编码发送。
// 渠道/模板物理删除；模板 code 唯一查重；channel_id 程序关联。审计列由 MetaObjectHandler 自动填充。
// 用 QueryWrapper(字符串列名)与 Go 列名逐字对齐。
@Service
class SmsService(
    private val channelMapper: SmsChannelMapper,
    private val templateMapper: SmsTemplateMapper,
    private val logMapper: SmsLogMapper,
    private val smsSender: SmsSender,
    private val objectMapper: ObjectMapper,
) {

    // ========== 渠道 ==========

    fun channelList(dto: SmsChannelListDto): Pair<List<SmsChannelEntity>, Long> {
        val page: Page<SmsChannelEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.asc("create_time"))
        val wrapper = QueryWrapper<SmsChannelEntity>()
        if (!dto.signature.isNullOrBlank()) wrapper.like("signature", dto.signature)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        val result = channelMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 启用渠道列表（模板下拉，仅 id/signature/code，对齐 NestJS channelEnabledList）
    fun channelEnabledList(): List<SmsChannelEntity> {
        val wrapper = QueryWrapper<SmsChannelEntity>()
            .select("id", "signature", "code")
            .eq("status", "0")
            .orderByAsc("create_time")
        return channelMapper.selectList(wrapper)
    }

    fun findChannelById(id: Int): SmsChannelEntity? = channelMapper.selectById(id)

    fun addChannel(channel: SmsChannelEntity) {
        channel.id = null
        channelMapper.insert(channel)
    }

    fun updateChannel(channel: SmsChannelEntity) {
        channel.id ?: throw ApiException("渠道不存在")
        val exist = findChannelById(channel.id!!) ?: throw ApiException("渠道不存在")
        // 出参已打码：回传打码值或留空时保持原密钥不覆盖
        if (isMaskedOrEmpty(channel.apiKey)) channel.apiKey = exist.apiKey
        if (isMaskedOrEmpty(channel.apiSecret)) channel.apiSecret = exist.apiSecret
        channelMapper.updateById(channel)
    }

    fun deleteChannel(ids: List<Int>) {
        if (ids.isEmpty()) return
        channelMapper.deleteByIds(ids)
    }

    // ========== 模板 ==========

    fun templateList(dto: SmsTemplateListDto): Pair<List<SmsTemplateEntity>, Long> {
        val page: Page<SmsTemplateEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.asc("create_time"))
        val wrapper = QueryWrapper<SmsTemplateEntity>()
        if (!dto.code.isNullOrBlank()) wrapper.like("code", dto.code)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        val result = templateMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    fun findTemplateById(id: Int): SmsTemplateEntity? = templateMapper.selectById(id)

    private fun findTemplateByCode(code: String?): SmsTemplateEntity? {
        if (code.isNullOrBlank()) return null
        return templateMapper.selectOne(QueryWrapper<SmsTemplateEntity>().eq("code", code).last("limit 1"))
    }

    // 新增模板（code 查重）
    fun addTemplate(template: SmsTemplateEntity) {
        if (findTemplateByCode(template.code) != null) throw ApiException("模板编码已存在")
        template.id = null
        templateMapper.insert(template)
    }

    // 修改模板（改了 code 时查重，排除自身）
    fun updateTemplate(template: SmsTemplateEntity) {
        val exist = template.id?.let { findTemplateById(it) } ?: throw ApiException("模板不存在")
        if (!template.code.isNullOrBlank() && template.code != exist.code && findTemplateByCode(template.code) != null) {
            throw ApiException("模板编码已存在")
        }
        templateMapper.updateById(template)
    }

    fun deleteTemplate(ids: List<Int>) {
        if (ids.isEmpty()) return
        templateMapper.deleteByIds(ids)
    }

    // ========== 日志 / 发送 ==========

    fun logList(dto: SmsLogListDto): Pair<List<SmsLogEntity>, Long> {
        val page: Page<SmsLogEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.desc("id"))
        val wrapper = QueryWrapper<SmsLogEntity>()
        if (!dto.mobile.isNullOrBlank()) wrapper.like("mobile", dto.mobile)
        if (!dto.sendStatus.isNullOrBlank()) wrapper.eq("send_status", dto.sendStatus)
        val result = logMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 按模板编码发短信，落发送日志，返回结果（对齐 NestJS sendSms，供登录验证码等业务调用）
    fun sendSms(mobile: String, templateCode: String, params: Map<String, Any?>?): SmsSendResult {
        val template = findTemplateByCode(templateCode)?.takeIf { it.status == "0" }
            ?: throw ApiException("短信模板不存在或已停用")
        val channel = template.channelId?.let { findChannelById(it) }?.takeIf { it.status == "0" }
            ?: throw ApiException("短信渠道不存在或已停用")
        val content = render(template.content ?: "", params)

        val log = SmsLogEntity()
        log.channelId = channel.id
        log.templateId = template.id
        log.templateCode = templateCode
        log.mobile = mobile
        log.content = content
        log.params = if (params != null) objectMapper.writeValueAsString(params) else null
        log.createTime = LocalDateTime.now(ZoneOffset.UTC)

        val result = smsSender.send(channel, mobile, content, template.apiTemplateId ?: "", params ?: emptyMap())
        log.sendStatus = if (result.success) "1" else "2"
        log.errorMsg = (result.error ?: "").take(512)
        logMapper.insert(log)
        return result
    }

    // 渲染 {param} 占位符（缺失参数原样保留）
    private fun render(content: String, params: Map<String, Any?>?): String {
        if (params == null) return content
        return Regex("\\{(\\w+)}").replace(content) { m ->
            val key = m.groupValues[1]
            params[key]?.toString() ?: "{$key}"
        }
    }

    // 出参打码后回传打码值或留空视为"不修改"
    private fun isMaskedOrEmpty(value: String?): Boolean = value.isNullOrEmpty() || value.all { it == '*' }
}
