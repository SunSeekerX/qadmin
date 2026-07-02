package com.qadmin.modules.infra.apilog

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import com.qadmin.common.TimeUtil
import org.springframework.stereotype.Service

// API 日志服务（对齐 NestJS api_log.service.ts）。
// 访问/错误日志均为日志表，物理删除；清理过期日志由 monitor/job CronJobs.apiLogCleanup 负责，本服务不重复。
@Service
class ApiLogService(
    private val accessMapper: ApiAccessLogMapper,
    private val errorMapper: ApiErrorLogMapper,
) {

    // ========== 写入（拦截器调用） ==========

    // 写访问日志（热路径）
    fun addAccessLog(log: ApiAccessLogEntity) {
        accessMapper.insert(log)
    }

    // 写错误日志（热路径）
    fun addErrorLog(log: ApiErrorLogEntity) {
        errorMapper.insert(log)
    }

    // ========== 访问日志 ==========

    // 分页查询访问日志：requestUrl 模糊，userId 精确，时间范围 [beginTime, endTime+1d)，按 id 倒序
    fun accessList(query: ApiAccessLogQuery): Pair<List<ApiAccessLogEntity>, Long> {
        val page: Page<ApiAccessLogEntity> = query.toPage()
        val wrapper = QueryWrapper<ApiAccessLogEntity>()
        if (!query.requestUrl.isNullOrBlank()) wrapper.like("request_url", query.requestUrl)
        if (query.userId != null) wrapper.eq("user_id", query.userId)
        // 业务时区日期 → UTC 墙钟（DB 恒 UTC），左闭右开 [当日00:00, 次日00:00)。对齐 NestJS bizDateRangeToUtc
        if (!query.beginTime.isNullOrBlank()) wrapper.ge("create_time", TimeUtil.bizDayStartUtc(query.beginTime!!))
        if (!query.endTime.isNullOrBlank()) wrapper.lt("create_time", TimeUtil.bizNextDayStartUtc(query.endTime!!))
        if (query.orderByColumn.isNullOrBlank()) wrapper.orderByDesc("id")
        val result = accessMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 清空访问日志（物理删除全表）
    fun cleanAccess() {
        accessMapper.delete(QueryWrapper())
    }

    // ========== 错误日志 ==========

    // 分页查询错误日志：requestUrl 模糊，processStatus 精确，按 id 倒序
    fun errorList(query: ApiErrorLogQuery): Pair<List<ApiErrorLogEntity>, Long> {
        val page: Page<ApiErrorLogEntity> = query.toPage()
        val wrapper = QueryWrapper<ApiErrorLogEntity>()
        if (!query.requestUrl.isNullOrBlank()) wrapper.like("request_url", query.requestUrl)
        if (!query.processStatus.isNullOrBlank()) wrapper.eq("process_status", query.processStatus)
        if (query.orderByColumn.isNullOrBlank()) wrapper.orderByDesc("id")
        val result = errorMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 更新错误日志处理状态（1已处理 2已忽略）
    fun updateErrorProcess(id: Int, processStatus: String) {
        val exist = errorMapper.selectById(id) ?: throw ApiException("错误日志不存在")
        exist.processStatus = processStatus
        errorMapper.updateById(exist)
    }
}
