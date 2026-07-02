package com.qadmin.modules.monitor.job

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import com.qadmin.common.TimeUtil
import org.springframework.stereotype.Service

// 定时任务服务：job 表 CRUD + 分页 + changeStatus + 立即执行。
// 方案A：调度由 DynamicJobScheduler 每分钟全表扫描 status='0' 完成，CRUD 不需注册/注销，
// 改动状态下一分钟 tick 自动生效。run 直接调 runOnce 立即执行一次（不抢锁）。物理删除。审计列由 MetaObjectHandler 自动填充。
@Service
class JobService(
    private val jobMapper: JobMapper,
    private val jobLogMapper: JobLogMapper,
    private val dynamicJobScheduler: DynamicJobScheduler,
) {

    // 分页查询任务列表（createTime 升序，对齐 NestJS order createTime:1）
    fun list(dto: JobListDto): Pair<List<JobEntity>, Long> {
        val page: Page<JobEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.asc("create_time"))
        val wrapper = buildWrapper(dto)
        val result = jobMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    private fun buildWrapper(dto: JobListDto): QueryWrapper<JobEntity> {
        val wrapper = QueryWrapper<JobEntity>()
        if (!dto.jobName.isNullOrBlank()) wrapper.like("job_name", dto.jobName)
        if (!dto.jobGroup.isNullOrBlank()) wrapper.eq("job_group", dto.jobGroup)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        return wrapper
    }

    fun findById(jobId: Int): JobEntity? = jobMapper.selectById(jobId)

    // 新增任务：先校验 invoke_target 已注册，再清主键插入（status='0' 下一分钟 tick 自动调度）
    fun create(job: JobEntity) {
        dynamicJobScheduler.assertHandler(job.invokeTarget)
        job.jobId = null
        jobMapper.insert(job)
    }

    // 编辑任务：先校验 invoke_target 已注册，再更新（状态变化下一分钟 tick 自动生效）
    fun update(job: JobEntity) {
        val jobId = job.jobId ?: throw ApiException("任务不存在", 500)
        if (findById(jobId) == null) throw ApiException("任务不存在", 500)
        dynamicJobScheduler.assertHandler(job.invokeTarget)
        jobMapper.updateById(job)
    }

    // 删除任务（批量物理删除）
    fun delete(jobIds: List<Int>) {
        if (jobIds.isEmpty()) return
        jobMapper.deleteByIds(jobIds)
    }

    // 更改任务状态（0 正常 1 暂停；下一分钟 tick 按新状态调度）
    fun changeStatus(jobId: Int, status: String, updateBy: String) {
        val job = findById(jobId) ?: throw ApiException("任务不存在", 500)
        job.status = status
        job.updateBy = updateBy
        jobMapper.updateById(job)
    }

    // 立即执行一次（直接反射调用 invokeTarget 并写 job_log，不抢锁）
    fun run(jobId: Int) {
        val job = findById(jobId) ?: throw ApiException("任务不存在", 500)
        val executed = dynamicJobScheduler.runOnce(job)
        if (!executed) throw ApiException("任务仍在运行，已按禁止并发策略跳过", 500)
    }

    // ========== 任务调度日志 ==========

    // 分页查询调度日志（createTime 升序，对齐 NestJS order createTime:1）
    fun jobLogList(dto: JobLogListDto): Pair<List<JobLogEntity>, Long> {
        val page: Page<JobLogEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.asc("create_time"))
        val wrapper = QueryWrapper<JobLogEntity>()
        if (!dto.jobName.isNullOrBlank()) wrapper.like("job_name", dto.jobName)
        if (!dto.jobGroup.isNullOrBlank()) wrapper.eq("job_group", dto.jobGroup)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        // 时间范围 [beginTime, endTime+1d)（对齐 NestJS createTime between）
        val begin = dto.params?.get("beginTime")
        val end = dto.params?.get("endTime")
        if (!begin.isNullOrBlank()) wrapper.ge("create_time", TimeUtil.bizDayStartUtc(begin))
        if (!end.isNullOrBlank()) wrapper.lt("create_time", TimeUtil.bizNextDayStartUtc(end))
        val result = jobLogMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 删除调度日志（批量物理删除）
    fun deleteJobLog(jobLogIds: List<Int>) {
        if (jobLogIds.isEmpty()) return
        jobLogMapper.deleteByIds(jobLogIds)
    }

    // 清空调度日志
    fun cleanJobLog() {
        jobLogMapper.delete(QueryWrapper())
    }
}
