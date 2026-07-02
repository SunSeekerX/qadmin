package com.qadmin.common

import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page

// 分页查询基类（对齐 NestJS PaginationDto + ParamsDto）
// 前端约定：pageNum/pageSize 分页；orderByColumn(驼峰列名)+isAsc(asc/desc) 排序；params[beginTime]/params[endTime] 时间范围
open class PageQuery {
    var pageNum: Long = 1
    var pageSize: Long = 10
    var orderByColumn: String? = null
    var isAsc: String? = null

    // 构建 MP 分页对象；排序列名做下划线转换 + 白名单防注入
    fun <T> toPage(): Page<T> {
        val page = Page<T>(pageNum.coerceAtLeast(1), pageSize.coerceIn(1, 1000))
        val col = orderByColumn
        if (!col.isNullOrBlank() && SAFE_COLUMN.matches(col)) {
            val asc = !"desc".equals(isAsc, ignoreCase = true)
            page.addOrder(if (asc) OrderItem.asc(camelToSnake(col)) else OrderItem.desc(camelToSnake(col)))
        }
        return page
    }

    companion object {
        private val SAFE_COLUMN = Regex("^[A-Za-z][A-Za-z0-9_]*$")
        private fun camelToSnake(s: String): String =
            s.replace(Regex("([a-z0-9])([A-Z])"), "$1_$2").lowercase()
    }
}
