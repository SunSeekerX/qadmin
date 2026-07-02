package com.qadmin.modules.biz.isay

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 随言实体（对标 NestJS BizIsay）。含完整审计列，继承 BaseEntity（审计列由 MetaObjectHandler 自动填 UTC）。物理删除。
@TableName("biz_isay")
class IsayEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var content: String? = null
    var status: String? = "0"
}
