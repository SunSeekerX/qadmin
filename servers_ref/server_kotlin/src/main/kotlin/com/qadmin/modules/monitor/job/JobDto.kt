package com.qadmin.modules.monitor.job

import com.qadmin.common.PageQuery

// 定时任务模块 DTO 集中管理（对齐 NestJS req-job.dto.ts）

// 分页查询任务列表
class JobListDto : PageQuery() {
    var jobName: String? = null
    var jobGroup: String? = null
    var status: String? = null
}

// 更改任务状态
class ChangeStatusDto {
    var jobId: Int = 0
    var status: String = "0"
}

// 立即执行一次
class JobRunDto {
    var jobGroup: String? = null
    var jobId: Int = 0
}

// 分页查询任务调度日志（params[beginTime]/params[endTime] 由 Spring 绑定为 params Map）
class JobLogListDto : PageQuery() {
    var jobName: String? = null
    var jobGroup: String? = null
    var status: String? = null
    var params: Map<String, String>? = null
}
