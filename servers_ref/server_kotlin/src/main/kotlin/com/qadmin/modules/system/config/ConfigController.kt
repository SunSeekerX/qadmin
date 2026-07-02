package com.qadmin.modules.system.config

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Keep
import com.qadmin.common.Log
import com.qadmin.common.RepeatSubmit
import com.qadmin.common.RequiresPermissions
import jakarta.servlet.http.HttpServletResponse
import jakarta.validation.Valid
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

// 系统参数控制器（对标 Go ConfigHandler、NestJS SysConfigController）
@RestController
@RequestMapping("/system/config")
class ConfigController(
    private val configService: ConfigService,
) {

    @GetMapping("/list")
    @RequiresPermissions(["system:config:query"])
    fun list(
        @ModelAttribute query: ConfigListQuery,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
    ): Any? {
        query.beginTime = beginTime
        query.endTime = endTime
        val (rows, total) = configService.list(query)
        return AjaxResult.page(rows, total)
    }

    // 按 key 懒查参数值（对齐 NestJS configKey 接口，需 system:config:query 权限防止敏感配置泄露）
    @GetMapping("/configKey/{configKey}")
    @RequiresPermissions(["system:config:query"])
    fun getByKey(@PathVariable configKey: String): Any? =
        DataObj.create(configService.lazyGetByKey(configKey))

    @DeleteMapping("/refreshCache")
    @RequiresPermissions(["system:config:remove"])
    @Log(title = "参数设置", businessType = BusinessType.CLEAN)
    fun refreshCache(): Any? {
        configService.refreshCache()
        return com.qadmin.common.Ok.success()
    }

    @GetMapping("/{configId}")
    @RequiresPermissions(["system:config:query"])
    fun getById(@PathVariable configId: Int): Any? = DataObj.create(configService.getById(configId))

    @PostMapping("/export")
    @RequiresPermissions(["system:config:export"])
    @RepeatSubmit
    @Log(title = "参数设置", businessType = BusinessType.EXPORT)
    @Keep
    fun export(
        @ModelAttribute query: ConfigListQuery,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
        response: HttpServletResponse,
    ) {
        query.beginTime = beginTime
        query.endTime = endTime
        val rows = configService.listForExport(query)
        val headers = listOf("参数主键", "参数名称", "参数键名", "参数键值", "系统内置")
        val data = rows.map {
            listOf(
                it.configId?.toString() ?: "",
                it.configName ?: "",
                it.configKey ?: "",
                it.configValue ?: "",
                it.configType ?: "",
            )
        }
        writeExcel(response, "config.xlsx", headers, data)
    }

    @PostMapping
    @RequiresPermissions(["system:config:add"])
    @RepeatSubmit
    @Log(title = "参数设置", businessType = BusinessType.INSERT)
    fun create(@RequestBody @Valid entity: ConfigEntity): Any? {
        // createBy/updateBy 由 MetaObjectHandler 自动填充
        configService.create(entity)
        return com.qadmin.common.Ok.success()
    }

    @PutMapping
    @RequiresPermissions(["system:config:edit"])
    @RepeatSubmit
    @Log(title = "参数设置", businessType = BusinessType.UPDATE)
    fun update(@RequestBody @Valid entity: ConfigEntity): Any? {
        // updateBy 由 MetaObjectHandler 自动填充
        configService.update(entity)
        return com.qadmin.common.Ok.success()
    }

    @DeleteMapping("/{configIds}")
    @RequiresPermissions(["system:config:remove"])
    @Log(title = "参数设置", businessType = BusinessType.DELETE)
    fun deleteConfigs(@PathVariable configIds: String): Any? {
        configService.deleteConfigs(parseIds(configIds))
        return com.qadmin.common.Ok.success()
    }

    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }

    // 简单 POI 导出：表头 + 行数据 → xlsx 写入响应流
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
