package com.qadmin.modules.system.sms

import com.qadmin.common.PageQuery

// 短信渠道分页查询参数（对齐 NestJS ReqSmsChannelListDto）
class SmsChannelListDto : PageQuery() {
    var signature: String? = null
    var status: String? = null
}

// 短信模板分页查询参数（对齐 NestJS ReqSmsTemplateListDto）
class SmsTemplateListDto : PageQuery() {
    var code: String? = null
    var status: String? = null
}

// 短信日志分页查询参数（对齐 NestJS ReqSmsLogListDto）
class SmsLogListDto : PageQuery() {
    var mobile: String? = null
    var sendStatus: String? = null
}

// 发送测试短信入参（对齐 NestJS ReqSendSmsDto）
class SendSmsDto {
    var mobile: String? = null
    var templateCode: String? = null
    var params: Map<String, Any?>? = null
}
