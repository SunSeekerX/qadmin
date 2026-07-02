package com.qadmin.modules.monitor.log

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.Keep
import com.qadmin.common.Log
import com.qadmin.common.RepeatSubmit
import com.qadmin.common.RequiresPermissions
import jakarta.servlet.http.HttpServletResponse
import org.apache.poi.xssf.usermodel.XSSFWorkbook
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController
import java.net.URLEncoder
import java.nio.charset.StandardCharsets

// 日志控制器（操作日志 + 登录日志合并，对齐 routes.go operlog/logininfor 段、NestJS log.controller.ts）
// 时间范围 params[beginTime]/params[endTime] 显式 @RequestParam 注入，与 system 模块一致。
@RestController
@RequestMapping("/monitor")
class LogController(
    private val logService: LogService,
) {

    // ========== 操作日志 ==========

    // 分页查询 GET /monitor/operlog/list
    @GetMapping("/operlog/list")
    @RequiresPermissions(["monitor:operlog:query"])
    fun operLogList(
        @ModelAttribute query: OperLogQuery,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
    ): Any? {
        query.beginTime = beginTime
        query.endTime = endTime
        val (rows, total) = logService.operLogList(query)
        return AjaxResult.page(rows, total)
    }

    // 导出 POST /monitor/operlog/export
    @PostMapping("/operlog/export")
    @RequiresPermissions(["monitor:operlog:export"])
    @RepeatSubmit
    @Log(title = "操作日志", businessType = BusinessType.EXPORT)
    @Keep
    fun operLogExport(
        @ModelAttribute query: OperLogQuery,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
        response: HttpServletResponse,
    ) {
        query.beginTime = beginTime
        query.endTime = endTime
        query.pageNum = 1
        query.pageSize = 10000
        val (rows, _) = logService.operLogList(query)
        val columns = listOf(
            "operId" to "访问编号",
            "title" to "系统模块",
            "requestMethod" to "请求方式",
            "operName" to "操作人员",
            "deptName" to "部门名称",
            "operIp" to "主机",
            "operLocation" to "操作地点",
            "status" to "操作状态",
            "errorMsg" to "错误消息",
            "operTime" to "操作日期",
        )
        val data = rows.map {
            mapOf(
                "operId" to it.operId, "title" to it.title, "requestMethod" to it.requestMethod,
                "operName" to it.operName, "deptName" to it.deptName, "operIp" to it.operIp,
                "operLocation" to it.operLocation, "status" to it.status, "errorMsg" to it.errorMsg,
                "operTime" to it.operTime?.toString(),
            )
        }
        writeExcel(response, "operlog.xlsx", columns, data)
    }

    // 删除 DELETE /monitor/operlog/{operLogIds}
    @DeleteMapping("/operlog/{operLogIds}")
    @RequiresPermissions(["monitor:operlog:remove"])
    @Log(title = "操作日志", businessType = BusinessType.DELETE)
    fun deleteOperLog(@PathVariable operLogIds: String): Any? {
        logService.deleteOperLog(parseIds(operLogIds))
        return com.qadmin.common.Ok.success()
    }

    // 清空 DELETE /monitor/operlog/clean（静态路径优先于 {operLogIds} 匹配）
    @DeleteMapping("/operlog/clean")
    @RequiresPermissions(["monitor:operlog:remove"])
    @Log(title = "操作日志", businessType = BusinessType.CLEAN)
    fun cleanOperLog(): Any? {
        logService.cleanOperLog()
        return com.qadmin.common.Ok.success()
    }

    // ========== 登录日志 ==========

    // 分页查询 GET /monitor/logininfor/list
    @GetMapping("/logininfor/list")
    @RequiresPermissions(["monitor:logininfor:query"])
    fun logininforList(
        @ModelAttribute query: LogininforQuery,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
    ): Any? {
        query.beginTime = beginTime
        query.endTime = endTime
        val (rows, total) = logService.logininforList(query)
        return AjaxResult.page(rows, total)
    }

    // 导出 POST /monitor/logininfor/export
    @PostMapping("/logininfor/export")
    @RequiresPermissions(["monitor:logininfor:export"])
    @RepeatSubmit
    @Log(title = "登录日志", businessType = BusinessType.EXPORT)
    @Keep
    fun logininforExport(
        @ModelAttribute query: LogininforQuery,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
        response: HttpServletResponse,
    ) {
        query.beginTime = beginTime
        query.endTime = endTime
        query.pageNum = 1
        query.pageSize = 10000
        val (rows, _) = logService.logininforList(query)
        val columns = listOf(
            "infoId" to "访问编号",
            "userName" to "用户名称",
            "ipaddr" to "地址",
            "loginLocation" to "登录地点",
            "browser" to "浏览器",
            "os" to "操作系统",
            "status" to "登录状态",
            "msg" to "描述",
            "loginTime" to "访问时间",
        )
        val data = rows.map {
            mapOf(
                "infoId" to it.infoId, "userName" to it.userName, "ipaddr" to it.ipaddr,
                "loginLocation" to it.loginLocation, "browser" to it.browser, "os" to it.os,
                "status" to it.status, "msg" to it.msg, "loginTime" to it.loginTime?.toString(),
            )
        }
        writeExcel(response, "logininfor.xlsx", columns, data)
    }

    // 清空 DELETE /monitor/logininfor/clean（静态路径优先于 {logininforIds} 匹配）
    @DeleteMapping("/logininfor/clean")
    @RequiresPermissions(["monitor:logininfor:remove"])
    @Log(title = "登录日志", businessType = BusinessType.CLEAN)
    fun cleanLogininfor(): Any? {
        logService.cleanLogininfor()
        return com.qadmin.common.Ok.success()
    }

    // 删除 DELETE /monitor/logininfor/{logininforIds}
    @DeleteMapping("/logininfor/{logininforIds}")
    @RequiresPermissions(["monitor:logininfor:remove"])
    @Log(title = "登录日志", businessType = BusinessType.DELETE)
    fun deleteLogininfor(@PathVariable logininforIds: String): Any? {
        logService.deleteLogininfor(parseIds(logininforIds))
        return com.qadmin.common.Ok.success()
    }

    // 逗号分隔 ID 串转 Int 列表
    private fun parseIds(ids: String): List<Int> =
        ids.split(",").mapNotNull { it.trim().toIntOrNull() }

    // 写 XLSX 到响应流（POI）
    private fun writeExcel(
        response: HttpServletResponse,
        filename: String,
        columns: List<Pair<String, String>>,
        rows: List<Map<String, Any?>>,
    ) {
        XSSFWorkbook().use { workbook ->
            val sheet = workbook.createSheet("Sheet1")
            val header = sheet.createRow(0)
            columns.forEachIndexed { i, col -> header.createCell(i).setCellValue(col.second) }
            rows.forEachIndexed { r, row ->
                val excelRow = sheet.createRow(r + 1)
                columns.forEachIndexed { c, col ->
                    excelRow.createCell(c).setCellValue(row[col.first]?.toString() ?: "")
                }
            }
            val encoded = URLEncoder.encode(filename, StandardCharsets.UTF_8).replace("+", "%20")
            response.contentType = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"
            response.setHeader("Content-Disposition", "attachment; filename=\"$filename\"; filename*=UTF-8''$encoded")
            workbook.write(response.outputStream)
            response.outputStream.flush()
        }
    }
}
