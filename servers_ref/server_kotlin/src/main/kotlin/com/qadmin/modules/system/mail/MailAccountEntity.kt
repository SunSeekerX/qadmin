package com.qadmin.modules.system.mail

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 邮箱账号实体（SMTP 发件账号，对齐 NestJS MailAccount）。物理删除。
// 凭据明文存储（本项目私有，评审已豁免）。审计列由 MetaObjectHandler 自动填充。
@TableName("mail_account")
class MailAccountEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var name: String? = ""
    var mail: String? = null
    var username: String? = ""
    var password: String? = ""
    var host: String? = ""
    var port: Int? = 465
    var ssl: String? = "1"
    var status: String? = "0"
}
