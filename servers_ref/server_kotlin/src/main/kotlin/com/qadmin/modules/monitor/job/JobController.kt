package com.qadmin.modules.monitor.job

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Keep
import com.qadmin.common.Log
import com.qadmin.common.RepeatSubmit
import com.qadmin.common.RequiresPermissions
import com.qadmin.common.UserContext
import jakarta.servlet.http.HttpServletResponse
import org.apache.poi.ss.usermodel.Workbook
import org.apache.poi.xssf.usermodel.XSSFWorkbook
import org.springframework.web.bind.annotation.DeleteMapping
import org.springframework.web.bind.annotation.GetMapping
import org.springframework.web.bind.annotation.ModelAttribute
import org.springframework.web.bind.annotation.PathVariable
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.PutMapping
import org.springframework.web.bind.annotation.RequestBody
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController
import java.net.URLEncoder
import java.nio.charset.StandardCharsets
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter

// 定时任务控制器（对标 NestJS JobController）。前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。
@RestController
@RequestMapping("/monitor")
class JobController(
    private val jobService: JobService,
) {
    private val exportTimeFmt = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss")

    // ========== 任务 ==========

    // 分页查询任务列表
    @GetMapping("/job/list")
    @RequiresPermissions(["monitor:job:query"])
    fun jobList(@ModelAttribute query: JobListDto): Any? {
        val (rows, total) = jobService.list(query)
        return AjaxResult.page(rows, total)
    }

    // 执行一次（须在 /job/{jobId} 之前，避免被变量路径吞掉）
    @PutMapping("/job/run")
    @RequiresPermissions(["monitor:job:edit"])
    @RepeatSubmit
    @Log(title = "定时任务", businessType = BusinessType.OTHER)
    fun run(@RequestBody dto: JobRunDto): Any? {
        jobService.run(dto.jobId)
        return com.qadmin.common.Ok.success()
    }

    // 更改任务状态
    @PutMapping("/job/changeStatus")
    @RequiresPermissions(["monitor:job:changeStatus"])
    @RepeatSubmit
    @Log(title = "定时任务", businessType = BusinessType.UPDATE)
    fun changeStatus(@RequestBody dto: ChangeStatusDto): Any? {
        jobService.changeStatus(dto.jobId, dto.status, UserContext.require().userName)
        return com.qadmin.common.Ok.success()
    }

    // 通过 id 查询任务
    @GetMapping("/job/{jobId}")
    @RequiresPermissions(["monitor:job:query"])
    fun oneJob(@PathVariable jobId: Int): Any? = DataObj.create(jobService.findById(jobId))

    // 新增任务
    @PostMapping("/job")
    @RequiresPermissions(["monitor:job:add"])
    @RepeatSubmit
    @Log(title = "定时任务", businessType = BusinessType.INSERT)
    fun addJob(@RequestBody job: JobEntity): Any? {
        val operator = UserContext.require().userName
        job.createBy = operator
        job.updateBy = operator
        jobService.create(job)
        return com.qadmin.common.Ok.success()
    }

    // 编辑任务
    @PutMapping("/job")
    @RequiresPermissions(["monitor:job:edit"])
    @RepeatSubmit
    @Log(title = "定时任务", businessType = BusinessType.UPDATE)
    fun updateJob(@RequestBody job: JobEntity): Any? {
        job.updateBy = UserContext.require().userName
        jobService.update(job)
        return com.qadmin.common.Ok.success()
    }

    // 删除任务（批量）
    @DeleteMapping("/job/{jobIds}")
    @RequiresPermissions(["monitor:job:remove"])
    @Log(title = "定时任务", businessType = BusinessType.DELETE)
    fun deleteJob(@PathVariable jobIds: String): Any? {
        jobService.delete(parseIds(jobIds))
        return com.qadmin.common.Ok.success()
    }

    @PostMapping("/job/export")
    @RequiresPermissions(["monitor:job:export"])
    @RepeatSubmit
    @Keep
    fun export(@ModelAttribute query: JobListDto, response: HttpServletResponse) {
        // 对齐 NestJS：导出当前页 rows（前端 download 透传当前 pageNum/pageSize）
        val (rows, _) = jobService.list(query)
        val headers = listOf("任务名称", "任务组名", "调用目标字符串", "cron执行表达式", "计划执行错误策略", "状态", "创建时间", "创建人", "备注")
        val data = rows.map {
            listOf(
                it.jobName ?: "",
                it.jobGroup ?: "",
                it.invokeTarget ?: "",
                it.cronExpression ?: "",
                when (it.misfirePolicy ?: "3") {
                    "1" -> "立即执行"
                    "2" -> "执行一次"
                    else -> "放弃执行"
                },
                if (it.status == "0") "正常" else "暂停",
                it.createTime?.let { ct -> ct.atZone(java.time.ZoneOffset.UTC).withZoneSameInstant(com.qadmin.common.TimeUtil.BIZ_ZONE).format(exportTimeFmt) } ?: "",
                it.createBy ?: "",
                it.remark ?: "",
            )
        }
        writeExcel(response, "job.xlsx", headers, data)
    }

    // ========== 任务调度日志 ==========

    // 分页查询调度日志（NestJS 无权限注解，仅鉴权）
    @GetMapping("/jobLog/list")
    @RequiresPermissions(["monitor:job:query"])
    fun jobLogList(
        @ModelAttribute query: JobLogListDto,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
    ): Any? {
        query.params = buildParams(beginTime, endTime)
        val (rows, total) = jobService.jobLogList(query)
        return AjaxResult.page(rows, total)
    }

    // 清空调度日志（须在 /jobLog/{jobLogIds} 之前）
    @DeleteMapping("/jobLog/clean")
    @RequiresPermissions(["monitor:job:remove"])
    fun cleanJobLog(): Any? {
        jobService.cleanJobLog()
        return com.qadmin.common.Ok.success()
    }

    // 删除调度日志（批量）
    @DeleteMapping("/jobLog/{jobLogIds}")
    @RequiresPermissions(["monitor:job:remove"])
    fun deleteJobLog(@PathVariable jobLogIds: String): Any? {
        jobService.deleteJobLog(parseIds(jobLogIds))
        return com.qadmin.common.Ok.success()
    }

    @PostMapping("/jobLog/export")
    @RequiresPermissions(["monitor:job:export"])
    @RepeatSubmit
    @Keep
    fun exportJobLog(
        @ModelAttribute query: JobLogListDto,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
        response: HttpServletResponse,
    ) {
        query.params = buildParams(beginTime, endTime)
        // 对齐 NestJS：导出当前页 rows（前端 download 透传当前 pageNum/pageSize）
        val (rows, _) = jobService.jobLogList(query)
        val headers = listOf("任务名称", "任务组名", "调用目标字符串", "日志信息", "执行状态", "异常信息", "创建时间")
        val data = rows.map {
            listOf(
                it.jobName ?: "",
                it.jobGroup ?: "",
                it.invokeTarget ?: "",
                it.jobMessage ?: "",
                if (it.status == "0") "成功" else "失败",
                it.exceptionInfo ?: "",
                it.createTime?.let { ct -> ct.atZone(java.time.ZoneOffset.UTC).withZoneSameInstant(com.qadmin.common.TimeUtil.BIZ_ZONE).format(exportTimeFmt) } ?: "",
            )
        }
        writeExcel(response, "joblog.xlsx", headers, data)
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }

    private fun buildParams(beginTime: String?, endTime: String?): Map<String, String>? {
        val params = linkedMapOf<String, String>()
        if (!beginTime.isNullOrBlank()) params["beginTime"] = beginTime
        if (!endTime.isNullOrBlank()) params["endTime"] = endTime
        return params.ifEmpty { null }
    }

    private fun writeExcel(response: HttpServletResponse, fileName: String, headers: List<String>, rows: List<List<String>>) {
        response.contentType = "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"
        val encoded = URLEncoder.encode(fileName, StandardCharsets.UTF_8).replace("+", "%20")
        response.setHeader("Content-Disposition", "attachment; filename=\"$fileName\"; filename*=UTF-8''$encoded")
        val workbook: Workbook = XSSFWorkbook()
        try {
            val sheet = workbook.createSheet("Sheet1")
            val headerRow = sheet.createRow(0)
            headers.forEachIndexed { i, h -> headerRow.createCell(i).setCellValue(h) }
            rows.forEachIndexed { r, row ->
                val excelRow = sheet.createRow(r + 1)
                row.forEachIndexed { c, value -> excelRow.createCell(c).setCellValue(value) }
            }
            workbook.write(response.outputStream)
            response.outputStream.flush()
        } finally {
            workbook.close()
        }
    }
}
