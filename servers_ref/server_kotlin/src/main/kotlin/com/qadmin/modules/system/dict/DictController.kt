package com.qadmin.modules.system.dict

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

// 字典管理控制器（对标 Go DictHandler、NestJS DictController）
// 前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径
@RestController
@RequestMapping("/system/dict")
class DictController(
    private val dictService: DictService,
) {

    // ========== 字典类型 ==========

    @GetMapping("/type/list")
    @RequiresPermissions(["system:dict:query"])
    fun listTypes(
        @ModelAttribute query: DictTypeListQuery,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
    ): Any? {
        query.beginTime = beginTime
        query.endTime = endTime
        val (rows, total) = dictService.listTypes(query)
        return AjaxResult.page(rows, total)
    }

    @GetMapping("/type/optionselect")
    @RequiresPermissions(["system:dict:query"])
    fun optionSelectTypes(): Any? = DataObj.create(dictService.optionSelectTypes())

    @DeleteMapping("/type/refreshCache")
    @RequiresPermissions(["system:dict:remove"])
    fun refreshCache(): Any? {
        dictService.refreshCache()
        return com.qadmin.common.Ok.success()
    }

    @GetMapping("/type/{typeId}")
    @RequiresPermissions(["system:dict:query"])
    fun getTypeById(@PathVariable typeId: Int): Any? = DataObj.create(dictService.getTypeById(typeId))

    @PostMapping("/type/export")
    @RequiresPermissions(["system:dict:export"])
    @RepeatSubmit
    @Log(title = "字典类型", businessType = BusinessType.EXPORT)
    @Keep
    fun exportTypes(
        @ModelAttribute query: DictTypeListQuery,
        @RequestParam(name = "params[beginTime]", required = false) beginTime: String?,
        @RequestParam(name = "params[endTime]", required = false) endTime: String?,
        response: HttpServletResponse,
    ) {
        query.beginTime = beginTime
        query.endTime = endTime
        val rows = dictService.listTypesForExport(query)
        val headers = listOf("字典编码", "字典名称", "字典类型", "状态")
        val data = rows.map {
            listOf(it.dictId?.toString() ?: "", it.dictName ?: "", it.dictType ?: "", it.status ?: "")
        }
        writeExcel(response, "dict_type.xlsx", headers, data)
    }

    @PostMapping("/type")
    @RequiresPermissions(["system:dict:add"])
    @RepeatSubmit
    @Log(title = "字典类型", businessType = BusinessType.INSERT)
    fun createType(@RequestBody @Valid entity: DictTypeEntity): Any? {
        // createBy/updateBy 由 MetaObjectHandler 自动填充
        dictService.createType(entity)
        return com.qadmin.common.Ok.success()
    }

    @PutMapping("/type")
    @RequiresPermissions(["system:dict:edit"])
    @RepeatSubmit
    @Log(title = "字典类型", businessType = BusinessType.UPDATE)
    fun updateType(@RequestBody @Valid entity: DictTypeEntity): Any? {
        // updateBy 由 MetaObjectHandler 自动填充
        dictService.updateType(entity)
        return com.qadmin.common.Ok.success()
    }

    @DeleteMapping("/type/{typeIds}")
    @RequiresPermissions(["system:dict:remove"])
    @Log(title = "字典类型", businessType = BusinessType.DELETE)
    fun deleteTypes(@PathVariable typeIds: String): Any? {
        dictService.deleteTypes(parseIds(typeIds))
        return com.qadmin.common.Ok.success()
    }

    // ========== 字典数据 ==========

    @GetMapping("/data/list")
    @RequiresPermissions(["system:dict:query"])
    fun listData(@ModelAttribute query: DictDataListQuery): Any? {
        val (rows, total) = dictService.listData(query)
        return AjaxResult.page(rows, total)
    }

    @GetMapping("/data/type/{dictType}")
    fun listDataByType(@PathVariable dictType: String): Any? =
        DataObj.create(dictService.listDataByType(dictType))

    @GetMapping("/data/{dictCode}")
    @RequiresPermissions(["system:dict:query"])
    fun getDataByCode(@PathVariable dictCode: Int): Any? =
        DataObj.create(dictService.getDataByCode(dictCode))

    @PostMapping("/data/export")
    @RequiresPermissions(["system:dict:export"])
    @RepeatSubmit
    @Log(title = "字典数据", businessType = BusinessType.EXPORT)
    @Keep
    fun exportData(@ModelAttribute query: DictDataListQuery, response: HttpServletResponse) {
        val rows = dictService.listDataForExport(query)
        val headers = listOf("字典编码", "字典排序", "字典标签", "字典键值", "样式属性（其他样式扩展）", "表格回显样式", "状态")
        val data = rows.map {
            listOf(
                it.dictCode?.toString() ?: "",
                it.dictSort?.toString() ?: "",
                it.dictLabel ?: "",
                it.dictValue ?: "",
                it.cssClass ?: "",
                it.listClass ?: "",
                it.status ?: "",
            )
        }
        writeExcel(response, "dict_data.xlsx", headers, data)
    }

    @PostMapping("/data")
    @RequiresPermissions(["system:dict:add"])
    @RepeatSubmit
    @Log(title = "字典数据", businessType = BusinessType.INSERT)
    fun createData(@RequestBody input: DictDataInput): Any? {
        dictService.createData(input)
        return com.qadmin.common.Ok.success()
    }

    @PutMapping("/data")
    @RequiresPermissions(["system:dict:edit"])
    @RepeatSubmit
    @Log(title = "字典数据", businessType = BusinessType.UPDATE)
    fun updateData(@RequestBody input: DictDataInput): Any? {
        dictService.updateData(input)
        return com.qadmin.common.Ok.success()
    }

    @DeleteMapping("/data/{dictDatas}")
    @RequiresPermissions(["system:dict:remove"])
    @Log(title = "字典数据", businessType = BusinessType.DELETE)
    fun deleteData(@PathVariable dictDatas: String): Any? {
        dictService.deleteData(parseIds(dictDatas))
        return com.qadmin.common.Ok.success()
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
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
