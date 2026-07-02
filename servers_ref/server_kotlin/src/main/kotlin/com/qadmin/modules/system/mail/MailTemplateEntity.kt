package com.qadmin.modules.system.mail

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 邮件模板实体（对齐 NestJS MailTemplate）。code 唯一；程序关联 account_id。物理删除。
// 审计列由 MetaObjectHandler 自动填充。
@TableName("mail_template")
class MailTemplateEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var code: String? = null
    var name: String? = ""
    var nickname: String? = ""
    var title: String? = ""
    var content: String? = ""

    @TableField("account_id")
    var accountId: Int? = 0
    var status: String? = "0"
}
