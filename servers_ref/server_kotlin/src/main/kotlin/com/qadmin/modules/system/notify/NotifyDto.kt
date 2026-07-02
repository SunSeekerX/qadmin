package com.qadmin.modules.system.notify

import com.qadmin.common.PageQuery

// 站内信查询/请求参数（对齐 NestJS notify.dto.ts）。模板新增/编辑直接用 NotifyTemplateEntity 作请求体。

// 模板分页查询（对齐 ReqNotifyTemplateListDto）
class NotifyTemplateListDto : PageQuery() {
    var name: String? = null
    var code: String? = null
    var status: String? = null
}

// 我的消息分页查询（对齐 ReqMyMessageListDto）
class MyMessageListDto : PageQuery() {
    var readStatus: String? = null
}

// 标记已读（对齐 ReqReadDto）
class ReadDto {
    var ids: List<Int> = emptyList()
}

// 按模板发送站内信（测试/手动，对齐 ReqSendNotifyDto）
class SendNotifyDto {
    var templateCode: String? = null
    var userId: Int? = null
    var params: Map<String, Any?>? = null
}
