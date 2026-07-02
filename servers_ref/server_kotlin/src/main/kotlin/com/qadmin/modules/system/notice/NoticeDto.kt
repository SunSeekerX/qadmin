package com.qadmin.modules.system.notice

import com.qadmin.common.PageQuery

// 通知公告分页查询参数（对齐 NestJS ReqNoeiceList / Go List 查询参数）
class NoticeListDto : PageQuery() {
    var noticeTitle: String? = null
    var createBy: String? = null
    var noticeType: String? = null
}
