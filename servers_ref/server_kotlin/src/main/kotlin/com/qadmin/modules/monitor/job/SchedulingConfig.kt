package com.qadmin.modules.monitor.job

import org.springframework.boot.autoconfigure.condition.ConditionalOnMissingBean
import org.springframework.context.annotation.Bean
import org.springframework.context.annotation.Configuration
import org.springframework.scheduling.TaskScheduler
import org.springframework.scheduling.concurrent.ThreadPoolTaskScheduler

// @Scheduled 默认线程池为单线程，会让长任务（Redis 内存采样、表大小采集）阻塞 WorkerRegistry 的 10s 心跳。
// 提供多线程 TaskScheduler 给所有 @Scheduled 任务（WorkerRegistry 心跳 + 本模块固定 cron）并行执行，互不阻塞。
// 用 ConditionalOnMissingBean 避免与 config 层（若后续提供）的调度器 bean 冲突。
@Configuration
class SchedulingConfig {

    @Bean
    @ConditionalOnMissingBean(TaskScheduler::class)
    fun taskScheduler(): TaskScheduler = ThreadPoolTaskScheduler().apply {
        poolSize = 4
        setThreadNamePrefix("qadmin-sched-")
        setWaitForTasksToCompleteOnShutdown(false)
        initialize()
    }
}
