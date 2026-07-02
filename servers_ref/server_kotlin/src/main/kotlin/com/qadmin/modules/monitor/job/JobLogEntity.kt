package com.qadmin.modules.monitor.job

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import java.time.LocalDateTime

// 任务执行日志（日志表从简）。status: 0正常 1失败。
@TableName("mon_job_log")
class JobLogEntity {
    @TableId(value = "job_log_id", type = IdType.AUTO)
    var jobLogId: Int? = null
    var jobName: String? = ""
    var jobGroup: String? = ""
    var invokeTarget: String? = ""
    var jobMessage: String? = null
    var status: String? = "0"
    var exceptionInfo: String? = ""
    var createTime: LocalDateTime? = null
}
