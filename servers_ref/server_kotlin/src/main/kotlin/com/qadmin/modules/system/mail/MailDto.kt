package com.qadmin.modules.system.mail

import com.qadmin.common.PageQuery

// 邮件模块查询/发送参数（对齐 NestJS mail.dto.ts）

// 账号分页查询：mail 模糊、status 精确
class MailAccountListDto : PageQuery() {
    var mail: String? = null
    var status: String? = null
}

// 模板分页查询：code 模糊、status 精确
class MailTemplateListDto : PageQuery() {
    var code: String? = null
    var status: String? = null
}

// 日志分页查询：toMail 模糊、sendStatus 精确
class MailLogListDto : PageQuery() {
    var toMail: String? = null
    var sendStatus: String? = null
}

// 发送测试邮件：按模板编码渲染并发送
class SendMailDto {
    var to: String? = null
    var templateCode: String? = null
    var params: Map<String, Any?>? = null
}
