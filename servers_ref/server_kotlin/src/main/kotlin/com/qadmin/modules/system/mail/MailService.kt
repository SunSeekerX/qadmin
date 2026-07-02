package com.qadmin.modules.system.mail

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import org.springframework.stereotype.Service
import java.time.LocalDateTime
import java.time.ZoneOffset

// 邮件服务（对标 NestJS mail.service.ts）：账号 CRUD、模板 CRUD(code 查重)、日志分页、按模板发送。
// 用 QueryWrapper(字符串列名)，物理删除；审计列由 MetaObjectHandler 自动填充。
@Service
class MailService(
    private val accountMapper: MailAccountMapper,
    private val templateMapper: MailTemplateMapper,
    private val mailLogMapper: MailLogMapper,
) {

    // 模板占位符渲染：{param} 替换为 params[param]，缺失保留原样（对齐 NestJS render）
    private fun render(content: String?, params: Map<String, Any?>?): String {
        val text = content ?: ""
        if (params.isNullOrEmpty()) return text
        return Regex("\\{(\\w+)}").replace(text) { m ->
            val key = m.groupValues[1]
            if (params.containsKey(key)) params[key]?.toString() ?: "" else "{$key}"
        }
    }

    // 按模板编码发邮件，落发送日志，返回结果
    fun send(to: String, templateCode: String, params: Map<String, Any?>?): MailSendResult {
        val template = templateMapper.selectOne(
            QueryWrapper<MailTemplateEntity>().eq("code", templateCode).eq("status", "0").last("limit 1"),
        ) ?: throw ApiException("邮件模板不存在或已停用")
        val account = accountMapper.selectOne(
            QueryWrapper<MailAccountEntity>().eq("id", template.accountId).eq("status", "0").last("limit 1"),
        ) ?: throw ApiException("邮箱账号不存在或已停用")
        val title = render(template.title, params)
        val content = render(template.content, params)
        val result = MailSender.send(account, to, title, content, template.nickname)
        val log = MailLogEntity()
        log.accountId = account.id
        log.templateId = template.id
        log.templateCode = templateCode
        log.toMail = to
        log.title = title
        log.content = content
        log.sendStatus = if (result.success) "1" else "2"
        log.errorMsg = (result.error ?: "").take(512)
        log.createTime = LocalDateTime.now(ZoneOffset.UTC)
        mailLogMapper.insert(log)
        return result
    }

    // ========== 账号 ==========

    // 分页查询账号：mail 模糊、status 精确，create_time 升序（对齐 NestJS order）
    fun accountList(dto: MailAccountListDto): Pair<List<MailAccountEntity>, Long> {
        val page: Page<MailAccountEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.asc("create_time"))
        val wrapper = QueryWrapper<MailAccountEntity>()
        if (!dto.mail.isNullOrBlank()) wrapper.like("mail", dto.mail)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        val result = accountMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 启用账号列表（模板下拉用，只取 id/name/mail）
    fun accountEnabledList(): List<MailAccountEntity> {
        val wrapper = QueryWrapper<MailAccountEntity>()
            .select("id", "name", "mail")
            .eq("status", "0")
            .orderByAsc("create_time")
        return accountMapper.selectList(wrapper)
    }

    fun findAccountById(id: Int): MailAccountEntity? = accountMapper.selectById(id)

    fun addAccount(account: MailAccountEntity) {
        account.id = null
        accountMapper.insert(account)
    }

    fun updateAccount(account: MailAccountEntity) {
        account.id ?: throw ApiException("账号不存在")
        accountMapper.selectById(account.id) ?: throw ApiException("账号不存在")
        accountMapper.updateById(account)
    }

    // 物理删除（批量）
    fun deleteAccount(ids: List<Int>) {
        if (ids.isEmpty()) return
        accountMapper.deleteByIds(ids)
    }

    // ========== 模板 ==========

    // 分页查询模板：code 模糊、status 精确，create_time 升序
    fun templateList(dto: MailTemplateListDto): Pair<List<MailTemplateEntity>, Long> {
        val page: Page<MailTemplateEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.asc("create_time"))
        val wrapper = QueryWrapper<MailTemplateEntity>()
        if (!dto.code.isNullOrBlank()) wrapper.like("code", dto.code)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        val result = templateMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    fun findTemplateById(id: Int): MailTemplateEntity? = templateMapper.selectById(id)

    // 通过模板编码查重
    private fun findTemplateByCode(code: String?): MailTemplateEntity? {
        if (code.isNullOrBlank()) return null
        return templateMapper.selectOne(QueryWrapper<MailTemplateEntity>().eq("code", code).last("limit 1"))
    }

    // 新增模板（code 查重）
    fun addTemplate(template: MailTemplateEntity) {
        if (findTemplateByCode(template.code) != null) throw ApiException("模板编码已存在")
        template.id = null
        templateMapper.insert(template)
    }

    // 修改模板（改了 code 时查重，排除自身）
    fun updateTemplate(template: MailTemplateEntity) {
        val exist = template.id?.let { templateMapper.selectById(it) } ?: throw ApiException("模板不存在")
        if (!template.code.isNullOrBlank() && template.code != exist.code && findTemplateByCode(template.code) != null) {
            throw ApiException("模板编码已存在")
        }
        templateMapper.updateById(template)
    }

    // 物理删除（批量）
    fun deleteTemplate(ids: List<Int>) {
        if (ids.isEmpty()) return
        templateMapper.deleteByIds(ids)
    }

    // ========== 日志 ==========

    // 分页查询发送日志：toMail 模糊、sendStatus 精确，id 倒序
    fun logList(dto: MailLogListDto): Pair<List<MailLogEntity>, Long> {
        val page: Page<MailLogEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.desc("id"))
        val wrapper = QueryWrapper<MailLogEntity>()
        if (!dto.toMail.isNullOrBlank()) wrapper.like("to_mail", dto.toMail)
        if (!dto.sendStatus.isNullOrBlank()) wrapper.eq("send_status", dto.sendStatus)
        val result = mailLogMapper.selectPage(page, wrapper)
        return result.records to result.total
    }
}
