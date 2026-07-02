package com.qadmin.modules.system.notify

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import com.qadmin.modules.infra.websocket.WebsocketService
import org.springframework.stereotype.Service
import java.time.LocalDateTime
import java.time.ZoneOffset

// 站内信服务（对标 NestJS NotifyService、芋道 system_notify）。模板物理删除；消息按 user_id 程序归属。
// 审计列由 MetaObjectHandler 在实体 insert/updateById 时自动填充；UpdateWrapper 批量更新不触发自动填充，手设 update_time/read_time(UTC)。
// sendBatch 用 insertBatch 一次 INSERT 多行，与 NestJS createQueryBuilder().insert().values(messages).execute() 语义对齐。
@Service
class NotifyService(
    private val templateMapper: NotifyTemplateMapper,
    private val messageMapper: NotifyMessageMapper,
    private val websocketService: WebsocketService,
) {

    // ========== 模板管理 ==========

    // 模板分页查询（create_time 升序，对齐 NestJS order:{createTime:1}）
    fun templateList(dto: NotifyTemplateListDto): Pair<List<NotifyTemplateEntity>, Long> {
        val page: Page<NotifyTemplateEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.asc("create_time"))
        val result = templateMapper.selectPage(page, buildTemplateWrapper(dto))
        return result.records to result.total
    }

    private fun buildTemplateWrapper(dto: NotifyTemplateListDto): QueryWrapper<NotifyTemplateEntity> {
        val wrapper = QueryWrapper<NotifyTemplateEntity>()
        if (!dto.name.isNullOrBlank()) wrapper.like("name", dto.name)
        if (!dto.code.isNullOrBlank()) wrapper.like("code", dto.code)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        return wrapper
    }

    fun findTemplateById(id: Int): NotifyTemplateEntity? = templateMapper.selectById(id)

    // 通过模板编码查重
    private fun findTemplateByCode(code: String?): NotifyTemplateEntity? {
        if (code.isNullOrBlank()) return null
        return templateMapper.selectOne(QueryWrapper<NotifyTemplateEntity>().eq("code", code).last("limit 1"))
    }

    // 新增模板（code 查重）
    fun addTemplate(template: NotifyTemplateEntity) {
        if (findTemplateByCode(template.code) != null) throw ApiException("模板编码已存在")
        template.id = null
        templateMapper.insert(template)
    }

    // 编辑模板（改了 code 时查重，排除自身）
    fun updateTemplate(template: NotifyTemplateEntity) {
        val exist = template.id?.let { findTemplateById(it) } ?: throw ApiException("模板不存在")
        if (!template.code.isNullOrBlank() && template.code != exist.code && findTemplateByCode(template.code) != null) {
            throw ApiException("模板编码已存在")
        }
        templateMapper.updateById(template)
    }

    // 删除模板（物理删除，批量）
    fun deleteTemplate(ids: List<Int>) {
        if (ids.isEmpty()) return
        templateMapper.deleteByIds(ids)
    }

    // ========== 发送（供其他业务调用） ==========

    // 按模板编码向单个用户发站内信。模板不存在或停用则报错。content 中 {key} 用 params 渲染。
    fun send(code: String?, userId: Int, params: Map<String, Any?>?) {
        if (code.isNullOrBlank()) throw ApiException("模板编码不能为空")
        val template = templateMapper.selectOne(
            QueryWrapper<NotifyTemplateEntity>().eq("code", code).eq("status", "0").last("limit 1"),
        ) ?: throw ApiException("通知模板[$code]不存在或已停用")
        val message = NotifyMessageEntity()
        message.userId = userId
        message.templateId = template.id ?: 0
        message.templateCode = code
        message.templateNickname = template.nickname
        message.templateContent = render(template.content, params)
        message.templateType = template.type
        message.readStatus = "0"
        messageMapper.insert(message)
        // 实时推送（尽力而为，不影响 DB 写入结果）
        try {
            websocketService.sendToUser(userId, "notify", mapOf("content" to message.templateContent))
        } catch (e: Exception) {
            System.err.println("[Notify] WS push failed userId=$userId")
            e.printStackTrace()
        }
    }

    // 批量向多个用户发同一模板（对标 NestJS sendBatch）。单条 INSERT 多行；逐用户推送 WS 事件（尽力而为）。
    fun sendBatch(code: String?, userIdArr: List<Int>, params: Map<String, Any?>?) {
        if (code.isNullOrBlank()) throw ApiException("模板编码不能为空")
        if (userIdArr.isEmpty()) return
        val template = templateMapper.selectOne(
            QueryWrapper<NotifyTemplateEntity>().eq("code", code).eq("status", "0").last("limit 1"),
        ) ?: throw ApiException("通知模板[$code]不存在或已停用")
        val content = render(template.content, params)
        val now = LocalDateTime.now(ZoneOffset.UTC)
        // 超过 1000 条按 1000 分片，防 max_allowed_packet 超限（对齐项目批量写入规范）
        userIdArr.chunked(1000) { chunk ->
            val messages = chunk.map { userId ->
                val m = NotifyMessageEntity()
                m.userId = userId
                m.templateId = template.id ?: 0
                m.templateCode = code
                m.templateNickname = template.nickname
                m.templateContent = content
                m.templateType = template.type
                m.readStatus = "0"
                m.createTime = now
                m.updateTime = now
                // create_by/update_by/remark NOT NULL DEFAULT ''，批量 insert 不触发 MetaObjectHandler，手动设空串
                m.createBy = ""
                m.updateBy = ""
                m.remark = ""
                m
            }
            messageMapper.insertBatch(messages)
        }
        // 逐用户实时推送（尽力而为，不影响 DB 写入结果）
        for (userId in userIdArr) {
            try {
                websocketService.sendToUser(userId, "notify", mapOf("content" to content))
            } catch (e: Exception) {
                System.err.println("[Notify] WS push failed userId=$userId")
                e.printStackTrace()
            }
        }
    }

    // ========== 我的消息 ==========

    // 我的站内信分页（按 id 倒序，可按 read_status 过滤）
    fun myList(userId: Int, dto: MyMessageListDto): Pair<List<NotifyMessageEntity>, Long> {
        val page: Page<NotifyMessageEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.desc("id"))
        val wrapper = QueryWrapper<NotifyMessageEntity>().eq("user_id", userId)
        if (!dto.readStatus.isNullOrBlank()) wrapper.eq("read_status", dto.readStatus)
        val result = messageMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 未读数量
    fun unreadCount(userId: Int): Long =
        messageMapper.selectCount(
            QueryWrapper<NotifyMessageEntity>().eq("user_id", userId).eq("read_status", "0"),
        )

    // 标记已读（仅本人未读消息）
    fun markRead(userId: Int, ids: List<Int>) {
        if (ids.isEmpty()) return
        val now = LocalDateTime.now(ZoneOffset.UTC)
        val wrapper = UpdateWrapper<NotifyMessageEntity>()
            .`in`("id", ids).eq("user_id", userId).eq("read_status", "0")
            .set("read_status", "1").set("read_time", now).set("update_time", now)
        messageMapper.update(null, wrapper)
    }

    // 全部已读（本人所有未读消息）
    fun markAllRead(userId: Int) {
        val now = LocalDateTime.now(ZoneOffset.UTC)
        val wrapper = UpdateWrapper<NotifyMessageEntity>()
            .eq("user_id", userId).eq("read_status", "0")
            .set("read_status", "1").set("read_time", now).set("update_time", now)
        messageMapper.update(null, wrapper)
    }

    // 删除本人消息（物理删除）
    fun deleteMessage(userId: Int, ids: List<Int>) {
        if (ids.isEmpty()) return
        messageMapper.delete(
            QueryWrapper<NotifyMessageEntity>().`in`("id", ids).eq("user_id", userId),
        )
    }

    // 纯函数：模板渲染，{key} 替换为 params[key]，缺失保留占位（对齐 NestJS render）
    private fun render(content: String?, params: Map<String, Any?>?): String {
        if (content.isNullOrEmpty()) return ""
        if (params.isNullOrEmpty()) return content
        return Regex("\\{(\\w+)}").replace(content) { match ->
            val key = match.groupValues[1]
            val value = params[key]
            if (value != null) value.toString() else "{$key}"
        }
    }
}
