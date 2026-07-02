package com.qadmin.modules.system.notify

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 站内信模板（对齐 NestJS NotifyTemplate）。code 发送时按此查找；物理删除。审计列由 MetaObjectHandler 自动填充。
// 列全为 snake_case，camelCase 属性靠 map-underscore-to-camel-case 自动映射，无需 @TableField。
@TableName("notify_template")
class NotifyTemplateEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var name: String? = null
    var code: String? = null
    var nickname: String? = ""
    var content: String? = null
    var type: String? = "system"
    var status: String? = "0"
}
