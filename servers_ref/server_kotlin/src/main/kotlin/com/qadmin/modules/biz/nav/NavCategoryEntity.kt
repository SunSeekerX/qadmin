package com.qadmin.modules.biz.nav

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 导航分类实体（对标 NestJS Category）。含完整审计列，继承 BaseEntity。物理删除。
@TableName("biz_nav_category")
class NavCategoryEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var name: String? = null
    var sort: Int? = 0
}
