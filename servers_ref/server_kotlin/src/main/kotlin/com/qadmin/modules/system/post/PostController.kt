package com.qadmin.modules.system.post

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
import org.springframework.web.bind.annotation.RestController
import java.net.URLEncoder
import java.nio.charset.StandardCharsets

// 岗位管理控制器（对标 Go PostHandler、NestJS PostController）
// 前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。端点清单逐行对照 routes.go 183-192。
@RestController
@RequestMapping("/system/post")
class PostController(private val postService: PostService) {

    // 分页查询岗位列表
    @GetMapping("/list")
    @RequiresPermissions(["system:post:query"])
    fun list(@ModelAttribute query: PostListDto): Any? {
        val (rows, total) = postService.list(query)
        return AjaxResult.page(rows, total)
    }

    // 导出岗位列表
    @PostMapping("/export")
    @RequiresPermissions(["system:post:export"])
    @RepeatSubmit
    @Log(title = "岗位管理", businessType = BusinessType.EXPORT)
    @Keep
    fun export(@ModelAttribute query: PostListDto, response: HttpServletResponse) {
        val rows = postService.listForExport(query)
        val headers = listOf("岗位ID", "岗位编码", "岗位名称", "显示顺序", "状态")
        val data = rows.map {
            listOf(
                it.postId?.toString() ?: "",
                it.postCode ?: "",
                it.postName ?: "",
                it.postSort?.toString() ?: "",
                it.status ?: "",
            )
        }
        writeExcel(response, "post.xlsx", headers, data)
    }

    // 通过 id 查询岗位详情
    @GetMapping("/{postId}")
    @RequiresPermissions(["system:post:query"])
    fun getById(@PathVariable postId: Int): Any? = DataObj.create(postService.findById(postId))

    // 新增岗位
    @PostMapping
    @RequiresPermissions(["system:post:add"])
    @RepeatSubmit
    @Log(title = "岗位管理", businessType = BusinessType.INSERT)
    fun create(@RequestBody @Valid post: PostEntity): Any? {
        postService.create(post)
        return com.qadmin.common.Ok.success()
    }

    // 修改岗位
    @PutMapping
    @RequiresPermissions(["system:post:edit"])
    @RepeatSubmit
    @Log(title = "岗位管理", businessType = BusinessType.UPDATE)
    fun update(@RequestBody @Valid post: PostEntity): Any? {
        postService.update(post)
        return com.qadmin.common.Ok.success()
    }

    // 批量删除岗位（物理删除）
    @DeleteMapping("/{postIds}")
    @RequiresPermissions(["system:post:remove"])
    @Log(title = "岗位管理", businessType = BusinessType.DELETE)
    fun delete(@PathVariable postIds: String): Any? {
        postService.delete(parseIds(postIds))
        return com.qadmin.common.Ok.success()
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }

    // 简单 POI 导出：表头 + 行数据 → xlsx 写入响应流（对齐 RoleController writeExcel）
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
