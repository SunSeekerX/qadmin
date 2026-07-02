package com.qadmin.modules.system.sms

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import java.time.LocalDateTime

// 短信发送日志（日志表，按约定不继承 BaseEntity）。send_status: 0待发 1成功 2失败。
// create_time 手设 LocalDateTime.now(ZoneOffset.UTC)。
@TableName("sms_log")
class SmsLogEntity {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null

    @TableField("channel_id")
    var channelId: Int? = 0

    @TableField("template_id")
    var templateId: Int? = 0

    @TableField("template_code")
    var templateCode: String? = ""

    var mobile: String? = ""
    var content: String? = null
    var params: String? = null

    @TableField("send_status")
    var sendStatus: String? = "0"

    @TableField("error_msg")
    var errorMsg: String? = ""

    @TableField("create_time")
    var createTime: LocalDateTime? = null
}
