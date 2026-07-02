package com.qadmin.modules.system.sms

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 短信渠道（对齐 NestJS SmsChannel）。code 渠道编码(debug/http/aliyun/tencent)。物理删除。
// 凭据(api_key/api_secret)本项目允许明文存储（评审豁免）。审计列由 MetaObjectHandler 自动填充。
@TableName("sms_channel")
class SmsChannelEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var signature: String? = ""
    var code: String? = null

    @TableField("api_url")
    var apiUrl: String? = ""

    @TableField("api_key")
    var apiKey: String? = ""

    @TableField("api_secret")
    var apiSecret: String? = ""

    var status: String? = "0"
}
