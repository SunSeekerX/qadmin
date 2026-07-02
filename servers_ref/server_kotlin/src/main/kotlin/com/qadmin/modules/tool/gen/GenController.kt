package com.qadmin.modules.tool.gen

import com.qadmin.common.AjaxResult
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Keep
import com.qadmin.common.Log
import com.qadmin.common.RequiresPermissions
import org.springframework.http.HttpHeaders
import org.springframework.http.MediaType
import org.springframework.http.ResponseEntity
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
import java.io.ByteArrayOutputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

// 代码生成控制器（对齐 NestJS GenController + 前端 http_api.js 端点）。
// 端点：list / db/list / preview/:id / genCode/:name / batchGenCode / synchDb/:name / :id(详情) / importTable / PUT / DELETE :ids
// 前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。
@RestController
@RequestMapping("/tool/gen")
class GenController(private val genService: GenService) {

    // 已导入的生成表分页
    @GetMapping("/list")
    @RequiresPermissions(["tool:gen:list"])
    fun list(@ModelAttribute query: GenTableListDto): Any? {
        val (rows, total) = genService.list(query)
        return AjaxResult.page(rows, total)
    }

    // 数据库待导入表分页
    @GetMapping("/db/list")
    @RequiresPermissions(["tool:gen:list"])
    fun dbList(@ModelAttribute query: DbTableListDto): Any? {
        val (rows, total) = genService.listDbTables(query)
        return AjaxResult.page(rows, total)
    }

    // 预览生成代码：data = { 路径: 源码 }
    @GetMapping("/preview/{tableId}")
    @RequiresPermissions(["tool:gen:preview"])
    fun preview(@PathVariable tableId: Long): Any? = DataObj.create(genService.preview(tableId))

    // 单表生成代码：NestJS 写盘后返回 { path }；这里直接返回 { 路径: 源码 } map（无服务器写盘，见 issues 权衡）
    @GetMapping("/genCode/{tableName}")
    @RequiresPermissions(["tool:gen:code"])
    @Log(title = "代码生成", businessType = BusinessType.OTHER)
    fun genCode(@PathVariable tableName: String): Any? = DataObj.create(genService.genFiles(tableName))

    // 批量生成代码：打 zip 流返回（对齐前端 $download.zip('/tool/gen/batchGenCode?tables=...')）
    @GetMapping("/batchGenCode")
    @RequiresPermissions(["tool:gen:code"])
    @Log(title = "代码生成", businessType = BusinessType.OTHER)
    @Keep
    fun batchGenCode(@RequestParam("tables") tables: String): ResponseEntity<ByteArray> {
        val tableNames = tables.split(",").map { it.trim() }.filter { it.isNotEmpty() }
        val files = genService.genFilesMulti(tableNames)
        val bytes = zip(files)
        val headers = HttpHeaders().apply {
            contentType = MediaType.parseMediaType("application/zip")
            add(HttpHeaders.CONTENT_DISPOSITION, "attachment; filename=\"qadmin.zip\"")
        }
        return ResponseEntity.ok().headers(headers).body(bytes)
    }

    // 同步数据库结构
    @GetMapping("/synchDb/{tableName}")
    @RequiresPermissions(["tool:gen:edit"])
    fun synchDb(@PathVariable tableName: String): Any? {
        genService.synchDb(tableName)
        return com.qadmin.common.Ok.success()
    }

    // 表 + 字段详情（editTable 用：data = { info, rows, tables }）
    @GetMapping("/{tableId}")
    @RequiresPermissions(["tool:gen:query"])
    fun getInfo(@PathVariable tableId: Long): Any? {
        val table = genService.getInfo(tableId)
        return DataObj.create(
            linkedMapOf(
                "info" to table,
                "rows" to (table.columns ?: emptyList<GenTableColumnEntity>()),
                "tables" to emptyList<Any>(),
            ),
        )
    }

    // 导入表（tables=a,b 查询参数）
    @PostMapping("/importTable")
    @RequiresPermissions(["tool:gen:import"])
    @Log(title = "代码生成", businessType = BusinessType.IMPORT)
    fun importTable(@RequestParam("tables") tables: String): Any? {
        genService.importTables(tables.split(",").map { it.trim() }.filter { it.isNotEmpty() })
        return com.qadmin.common.Ok.success()
    }

    // 修改生成配置
    @PutMapping
    @RequiresPermissions(["tool:gen:edit"])
    @Log(title = "代码生成", businessType = BusinessType.UPDATE)
    fun update(@RequestBody dto: UpdateGenTableDto): Any? {
        genService.update(dto)
        return com.qadmin.common.Ok.success()
    }

    // 删除生成配置（tableIds=a,b）
    @DeleteMapping("/{tableIds}")
    @RequiresPermissions(["tool:gen:remove"])
    @Log(title = "代码生成", businessType = BusinessType.DELETE)
    fun delete(@PathVariable tableIds: String): Any? {
        genService.delete(tableIds.split(",").mapNotNull { it.trim().toLongOrNull() })
        return com.qadmin.common.Ok.success()
    }

    // { 相对路径: 源码 } → zip 字节数组
    private fun zip(files: Map<String, String>): ByteArray {
        val baos = ByteArrayOutputStream()
        ZipOutputStream(baos).use { zos ->
            for ((path, content) in files) {
                zos.putNextEntry(ZipEntry(path))
                zos.write(content.toByteArray(Charsets.UTF_8))
                zos.closeEntry()
            }
        }
        return baos.toByteArray()
    }
}
