package com.qadmin.modules.biz.isay

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import org.springframework.stereotype.Service

// 随言服务（对标 NestJS IsayService）。审计列由 MetaObjectHandler 自动填充(UTC)，物理删除。
@Service
class IsayService(private val isayMapper: IsayMapper) {

    // 后台分页（status/keyword 过滤，create_time DESC）
    fun list(dto: IsayListDto): Pair<List<IsayEntity>, Long> {
        val page: Page<IsayEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.desc("create_time"))
        val wrapper = buildWrapper(dto)
        val result = isayMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 公开列表（免登录，status 强制 0，只返回 id/content/createTime，create_time DESC）
    fun publicList(dto: IsayListDto): Pair<List<Map<String, Any?>>, Long> {
        dto.status = "0"
        val page: Page<IsayEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.desc("create_time"))
        val wrapper = buildWrapper(dto).select("id", "content", "create_time")
        val result = isayMapper.selectPage(page, wrapper)
        val rows = result.records.map { mapOf("id" to it.id, "content" to it.content, "createTime" to it.createTime) }
        return rows to result.total
    }

    // 详情（不存在返回 null，HTTP 200；不抛 500）
    fun findById(id: Int): IsayEntity? = isayMapper.selectById(id)

    // 新增（content 必填；createBy/updateBy 由 MetaObjectHandler 取当前用户名填充）
    fun add(dto: CreateIsayDto): IsayEntity {
        val content = dto.content ?: throw ApiException("内容不能为空")
        val entity = IsayEntity().apply {
            this.content = content
            status = dto.status ?: "0"
        }
        isayMapper.insert(entity)
        return entity
    }

    // 修改（只改 content/status；updateBy 由 MetaObjectHandler 取当前用户名填充）
    fun update(dto: UpdateIsayDto): IsayEntity? {
        val id = dto.id ?: throw ApiException("ID不能为空")
        val exist = findById(id) ?: return null
        dto.content?.let { exist.content = it }
        dto.status?.let { exist.status = it }
        isayMapper.updateById(exist)
        return findById(id)
    }

    // 批量删除（WHERE IN）
    fun deleteByIds(ids: List<Int>) {
        if (ids.isEmpty()) return
        isayMapper.deleteByIds(ids)
    }

    // 构建查询条件：status 精确匹配，keyword 模糊 content
    private fun buildWrapper(dto: IsayListDto): QueryWrapper<IsayEntity> {
        val wrapper = QueryWrapper<IsayEntity>()
        dto.status?.takeIf { it.isNotBlank() }?.let { wrapper.eq("status", it) }
        dto.keyword?.takeIf { it.isNotBlank() }?.let { wrapper.like("content", it) }
        return wrapper
    }
}
