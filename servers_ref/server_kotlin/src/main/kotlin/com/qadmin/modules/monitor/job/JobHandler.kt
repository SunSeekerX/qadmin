package com.qadmin.modules.monitor.job

import org.slf4j.LoggerFactory
import org.springframework.stereotype.Component

// 定时任务 handler（方案A）：invoke_target 是 handler key（非反射方法串）。
// 各后端注册同名 handler，到点的 job 抢分钟锁后由命中本端的同名 handler 执行。
// 新增定时任务 = 实现一个 JobHandler bean，name() 返回唯一 key，在 job 表把 invoke_target 设为该 key。
interface JobHandler {
    fun name(): String
    fun execute()
}

// 内置演示 handler（对齐 migrate_pending 把种子任务迁为 invoke_target='demo'）
@Component
class DemoJobHandler : JobHandler {
    private val log = LoggerFactory.getLogger(javaClass)
    override fun name(): String = "demo"
    override fun execute() {
        log.info("[demo job] 执行演示定时任务")
    }
}
