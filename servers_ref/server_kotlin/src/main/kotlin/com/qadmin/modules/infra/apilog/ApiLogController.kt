package com.qadmin.modules.infra.apilog

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.Log
import com.qadmin.common.RequiresPermissions
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController

// API 日志控制器（对齐 NestJS api_log.controller.ts、前端 http_api.js /infra/api-log/*）
// 前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。
@RestController
@RequestMapping("/infra/api-log")
class ApiLogController(private val apiLogService: ApiLogService) {

    // 分页查询访问日志 GET /infra/api-log/access/list
    @GetMapping("/access/list")
    @RequiresPermissions(["infra:api-access-log:query"])
    fun accessList(
        @ModelAttribute query: ApiAccessLogQuery,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
    ): Any? {
        query.beginTime = beginTime
        query.endTime = endTime
        val (rows, total) = apiLogService.accessList(query)
        return AjaxResult.page(rows, total)
    }

    // 清空访问日志 DELETE /infra/api-log/access/clean
    @DeleteMapping("/access/clean")
    @RequiresPermissions(["infra:api-access-log:remove"])
    @Log(title = "API访问日志", businessType = BusinessType.CLEAN)
    fun cleanAccess(): Any? {
        apiLogService.cleanAccess()
        return com.qadmin.common.Ok.success()
    }

    // 分页查询错误日志 GET /infra/api-log/error/list
    @GetMapping("/error/list")
    @RequiresPermissions(["infra:api-error-log:query"])
    fun errorList(@ModelAttribute query: ApiErrorLogQuery): Any? {
        val (rows, total) = apiLogService.errorList(query)
        return AjaxResult.page(rows, total)
    }

    // 更新错误日志处理状态 PUT /infra/api-log/error/{id}/process?status=1
    @PutMapping("/error/{id}/process")
    @RequiresPermissions(["infra:api-error-log:edit"])
    @Log(title = "API错误日志", businessType = BusinessType.UPDATE)
    fun process(@PathVariable id: Int, @RequestParam status: String): Any? {
        apiLogService.updateErrorProcess(id, status)
        return com.qadmin.common.Ok.success()
    }
}
