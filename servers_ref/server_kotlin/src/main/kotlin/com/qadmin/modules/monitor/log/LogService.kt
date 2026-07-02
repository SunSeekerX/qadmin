package com.qadmin.modules.monitor.log

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.PageQuery
import com.qadmin.common.TimeUtil
import org.springframework.stereotype.Service

// 日志服务（操作日志 + 登录日志，对齐 NestJS log.service.ts、Go OperLogHandler/LoginLogHandler）
// 日志表不继承 BaseEntity，时间在写入处手动设 UTC（addOperLog 由 OperationLogAspect 调用，addLogininfor 由登录链路调用）。
@Service
class LogService(
    private val operLogMapper: OperLogMapper,
    private val logininforMapper: LogininforMapper,
) {

    // ========== 操作日志 ==========

    // 新增操作日志（operTime 由调用方设好）
    fun addOperLog(operLog: OperLogEntity) {
        operLogMapper.insert(operLog)
    }

    // 分页查询操作日志：title/operName 模糊，businessType/status 精确，时间范围 [beginTime, endTime+1d)，按 oper_time 倒序
    fun operLogList(query: OperLogQuery): Pair<List<OperLogEntity>, Long> {
        val page: Page<OperLogEntity> = query.toPage()
        val wrapper = QueryWrapper<OperLogEntity>()
        if (!query.title.isNullOrBlank()) wrapper.like("title", query.title)
        if (!query.operName.isNullOrBlank()) wrapper.like("oper_name", query.operName)
        if (!query.businessType.isNullOrBlank()) wrapper.eq("business_type", query.businessType)
        if (!query.status.isNullOrBlank()) wrapper.eq("status", query.status)
        if (!query.beginTime.isNullOrBlank()) wrapper.ge("oper_time", TimeUtil.bizDayStartUtc(query.beginTime!!))
        if (!query.endTime.isNullOrBlank()) wrapper.lt("oper_time", TimeUtil.bizNextDayStartUtc(query.endTime!!))
        wrapper.orderByDesc("oper_time")
        val result = operLogMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 删除操作日志（物理删除，oper_id IN ...）
    fun deleteOperLog(ids: List<Int>) {
        if (ids.isEmpty()) return
        operLogMapper.deleteByIds(ids)
    }

    // 清空操作日志
    fun cleanOperLog() {
        operLogMapper.delete(QueryWrapper())
    }

    // ========== 登录日志 ==========

    // 新增登录日志（loginTime 由调用方设好）
    fun addLogininfor(logininfor: LogininforEntity) {
        logininforMapper.insert(logininfor)
    }

    // 分页查询登录日志：userName/ipaddr 模糊，status 精确，时间范围，默认 info_id 倒序
    fun logininforList(query: LogininforQuery): Pair<List<LogininforEntity>, Long> {
        val page: Page<LogininforEntity> = query.toPage()
        val wrapper = QueryWrapper<LogininforEntity>()
        if (!query.userName.isNullOrBlank()) wrapper.like("user_name", query.userName)
        if (!query.ipaddr.isNullOrBlank()) wrapper.like("ipaddr", query.ipaddr)
        if (!query.status.isNullOrBlank()) wrapper.eq("status", query.status)
        if (!query.beginTime.isNullOrBlank()) wrapper.ge("login_time", TimeUtil.bizDayStartUtc(query.beginTime!!))
        if (!query.endTime.isNullOrBlank()) wrapper.lt("login_time", TimeUtil.bizNextDayStartUtc(query.endTime!!))
        // 无显式排序时默认 info_id 倒序（PageQuery.toPage 已按 orderByColumn 加排序，这里补默认）
        if (query.orderByColumn.isNullOrBlank()) wrapper.orderByDesc("info_id")
        val result = logininforMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 删除登录日志（物理删除，info_id IN ...）
    fun deleteLogininfor(ids: List<Int>) {
        if (ids.isEmpty()) return
        logininforMapper.deleteByIds(ids)
    }

    // 清空登录日志
    fun cleanLogininfor() {
        logininforMapper.delete(QueryWrapper())
    }
}

// 操作日志查询 DTO（时间范围 params[beginTime]/params[endTime] 由控制器显式 @RequestParam 注入，与 system 模块一致）
class OperLogQuery : PageQuery() {
    var title: String? = null
    var operName: String? = null
    var businessType: String? = null
    var status: String? = null
    var beginTime: String? = null
    var endTime: String? = null
}

// 登录日志查询 DTO
class LogininforQuery : PageQuery() {
    var userName: String? = null
    var ipaddr: String? = null
    var status: String? = null
    var beginTime: String? = null
    var endTime: String? = null
}
