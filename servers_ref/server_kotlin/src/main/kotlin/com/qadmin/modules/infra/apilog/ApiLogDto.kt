package com.qadmin.modules.infra.apilog

import com.qadmin.common.PageQuery

// 访问日志分页查询参数（对齐 NestJS ReqApiAccessLogListDto）
// 时间范围 params[beginTime]/params[endTime] 由控制器显式 @RequestParam 注入。
class ApiAccessLogQuery : PageQuery() {
    var requestUrl: String? = null
    var userId: Int? = null
    var beginTime: String? = null
    var endTime: String? = null
}

// 错误日志分页查询参数（对齐 NestJS ReqApiErrorLogListDto）
class ApiErrorLogQuery : PageQuery() {
    var requestUrl: String? = null
    var processStatus: String? = null
}
