package com.qadmin.modules.system.mail

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import java.time.LocalDateTime

// 邮件发送日志（日志表，按约定不继承 BaseEntity）。createTime 在写入处手设 UTC。
// send_status: 0待发 1成功 2失败
@TableName("mail_log")
class MailLogEntity {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null

    @TableField("account_id")
    var accountId: Int? = 0

    @TableField("template_id")
    var templateId: Int? = 0

    @TableField("template_code")
    var templateCode: String? = ""

    @TableField("to_mail")
    var toMail: String? = ""
    var title: String? = ""
    var content: String? = null

    @TableField("send_status")
    var sendStatus: String? = "0"

    @TableField("error_msg")
    var errorMsg: String? = ""

    @TableField("create_time")
    var createTime: LocalDateTime? = null
}
