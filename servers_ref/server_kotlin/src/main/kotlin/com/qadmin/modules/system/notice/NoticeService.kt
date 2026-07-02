package com.qadmin.modules.system.notice

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import com.qadmin.common.UserContext
import org.springframework.stereotype.Service

// 通知公告服务。物理删除；notice_content 为 longtext。审计列由 MetaObjectHandler 自动填充。
// 用 QueryWrapper(字符串列名)：避免 Kotlin 属性引用 SFunction 解析坑，与 Go 列名逐字对齐。
@Service
class NoticeService(private val noticeMapper: NoticeMapper) {

    // 分页查询（notice_id 降序，对齐 Go List）
    fun list(dto: NoticeListDto): Pair<List<NoticeEntity>, Long> {
        val page: Page<NoticeEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) {
            page.addOrder(OrderItem.desc("notice_id"))
        }
        val wrapper = QueryWrapper<NoticeEntity>()
        if (!dto.noticeTitle.isNullOrBlank()) wrapper.like("notice_title", dto.noticeTitle)
        if (!dto.createBy.isNullOrBlank()) wrapper.like("create_by", dto.createBy)
        if (!dto.noticeType.isNullOrBlank()) wrapper.eq("notice_type", dto.noticeType)
        // 列表不取 notice_content(longtext)，对齐 NestJS select / Go 行映射
        wrapper.select("notice_id", "notice_title", "notice_type", "status", "create_by", "create_time")
        val result = noticeMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    fun findById(noticeId: Int): NoticeEntity? = noticeMapper.selectById(noticeId)

    // 新增公告（设置租户号）
    fun create(notice: NoticeEntity) {
        notice.noticeId = null
        notice.tenantId = UserContext.require().tenantId
        noticeMapper.insert(notice)
    }

    // 修改公告
    fun update(notice: NoticeEntity) {
        val exist = notice.noticeId?.let { findById(it) } ?: throw ApiException("公告不存在")
        notice.tenantId = exist.tenantId
        noticeMapper.updateById(notice)
    }

    // 物理删除（批量）
    fun delete(noticeIds: List<Int>) {
        if (noticeIds.isEmpty()) return
        noticeMapper.deleteByIds(noticeIds)
    }
}
