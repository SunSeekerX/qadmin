package com.qadmin.modules.system.sms

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 短信模板（对齐 NestJS SmsTemplate）。code 模板编码唯一；channel_id 程序关联渠道。物理删除。
// content 支持 {param} 占位。审计列由 MetaObjectHandler 自动填充。
@TableName("sms_template")
class SmsTemplateEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var code: String? = null
    var name: String? = ""
    var content: String? = null

    @TableField("api_template_id")
    var apiTemplateId: String? = ""

    @TableField("channel_id")
    var channelId: Int? = 0

    var status: String? = "0"
}
