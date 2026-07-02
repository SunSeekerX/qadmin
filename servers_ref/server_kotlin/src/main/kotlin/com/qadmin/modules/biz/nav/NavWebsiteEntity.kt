package com.qadmin.modules.biz.nav

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 导航网站实体（对标 NestJS Website）。含完整审计列，继承 BaseEntity。物理删除。
// categoryId 在 DB 是 camelCase 列名，用 @TableField 原样映射。
@TableName("biz_nav_website")
class NavWebsiteEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var name: String? = null
    var description: String? = ""
    var url: String? = null
    var color: String? = null
    var sort: Int? = 0

    @TableField("categoryId")
    var categoryId: Int? = null
}
