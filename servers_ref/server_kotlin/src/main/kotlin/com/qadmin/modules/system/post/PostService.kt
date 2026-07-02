package com.qadmin.modules.system.post

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import com.qadmin.common.UserContext
import org.springframework.stereotype.Service

// 岗位服务。post_code 唯一校验；物理删除。审计列由 MetaObjectHandler 自动填充。
// 用 QueryWrapper(字符串列名)而非 LambdaQueryWrapper：避免 Kotlin 属性引用 SFunction 解析坑，与 Go 列名逐字对齐。
@Service
class PostService(private val postMapper: PostMapper) {

    // 分页查询（post_sort/create_time 升序，对齐 NestJS order）
    fun list(dto: PostListDto): Pair<List<PostEntity>, Long> {
        val page: Page<PostEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) {
            page.addOrder(OrderItem.asc("post_sort"))
            page.addOrder(OrderItem.asc("create_time"))
        }
        val result = postMapper.selectPage(page, buildWrapper(dto))
        return result.records to result.total
    }

    // 导出用全量查询（最多 10000 条，对齐 Go Export）
    fun listForExport(dto: PostListDto): List<PostEntity> {
        val wrapper = buildWrapper(dto)
        wrapper.orderByAsc("post_sort").last("limit 10000")
        return postMapper.selectList(wrapper)
    }

    private fun buildWrapper(dto: PostListDto): QueryWrapper<PostEntity> {
        val wrapper = QueryWrapper<PostEntity>()
        if (!dto.postCode.isNullOrBlank()) wrapper.like("post_code", dto.postCode)
        if (!dto.postName.isNullOrBlank()) wrapper.like("post_name", dto.postName)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        return wrapper
    }

    fun findById(postId: Int): PostEntity? = postMapper.selectById(postId)

    // 通过岗位编码查重
    private fun findByPostCode(postCode: String?): PostEntity? {
        if (postCode.isNullOrBlank()) return null
        return postMapper.selectOne(QueryWrapper<PostEntity>().eq("post_code", postCode).last("limit 1"))
    }

    // 新增岗位（post_code 查重 + 设置租户号）
    fun create(post: PostEntity) {
        if (findByPostCode(post.postCode) != null) throw ApiException("岗位编码已存在，请更换")
        post.postId = null
        post.tenantId = UserContext.require().tenantId
        postMapper.insert(post)
    }

    // 修改岗位（NestJS 不校验 postCode 唯一性，对齐去掉校验）
    fun update(post: PostEntity) {
        val exist = post.postId?.let { findById(it) } ?: throw ApiException("岗位不存在")
        post.tenantId = exist.tenantId
        postMapper.updateById(post)
    }

    // 物理删除（批量）
    fun delete(postIds: List<Int>) {
        if (postIds.isEmpty()) return
        postMapper.deleteByIds(postIds)
    }
}
