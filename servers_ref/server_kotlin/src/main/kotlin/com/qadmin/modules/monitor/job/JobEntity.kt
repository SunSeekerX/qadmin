package com.qadmin.modules.monitor.job

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity

// 定时任务。status: 0正常 1暂停；concurrent: 0允许 1禁止；misfirePolicy: 1立即 2一次 3放弃；tenantScope: 0系统级忽略租户 1按租户遍历执行。
@TableName("sys_job")
class JobEntity : BaseEntity() {
    @TableId(value = "job_id", type = IdType.AUTO)
    var jobId: Int? = null
    var jobName: String? = ""
    var jobGroup: String? = "DEFAULT"
    var invokeTarget: String? = null
    var cronExpression: String? = ""
    var misfirePolicy: String? = "3"
    // 对齐 NestJS 实体列默认值 default:'1'：0=允许并发，1=禁止并发
    var concurrent: String? = "1"
    var status: String? = "0"
    // 租户范围（0系统级忽略租户 1按租户遍历执行），对齐 NestJS MonJob.tenantScope
    var tenantScope: String? = "0"
}
