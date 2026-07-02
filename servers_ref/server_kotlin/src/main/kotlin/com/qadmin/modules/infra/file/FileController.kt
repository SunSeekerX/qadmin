package com.qadmin.modules.infra.file

import com.qadmin.common.AjaxResult
import com.qadmin.common.ApiException
import com.qadmin.common.BusinessType
import com.qadmin.common.DataObj
import com.qadmin.common.Keep
import com.qadmin.common.Log
import com.qadmin.common.RequiresPermissions
import com.qadmin.config.AppProps
import jakarta.servlet.http.HttpServletResponse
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
import org.springframework.web.multipart.MultipartFile
import java.io.File
import java.net.URLEncoder
import java.nio.charset.StandardCharsets

// 文件管理控制器（对标 NestJS FileController、芋道 infra file）
// 前缀 /api-kotlin 由 WebConfig 自动加，这里只写相对路径。
// 存储配置路由（config/**）须在文件通用路由前声明，避免段冲突误判（与 NestJS 一致）。
@RestController
@RequestMapping("/infra/file")
class FileController(
    private val fileService: FileService,
    private val appProps: AppProps,
) {

    // 上传文件（走主配置，落本地，返回 {id,name,url,size}）
    @PostMapping("/upload")
    @RequiresPermissions(["infra:file:add"])
    fun upload(@RequestParam("file") file: MultipartFile?): Any? {
        val record = fileService.upload(file)
        return DataObj.create(
            linkedMapOf(
                "id" to record.id,
                "name" to record.name,
                "url" to record.url,
                "size" to record.size,
            ),
        )
    }

    // 下载文件（需鉴权，按 id 读本地存储内容写响应流）。去 @Public，要求 infra:file:query 防匿名 IDOR（对齐 NestJS）
    @GetMapping("/download/{id}")
    @RequiresPermissions(["infra:file:query"])
    @Keep
    fun download(@PathVariable id: Int, response: HttpServletResponse) {
        val record = fileService.fileById(id) ?: throw ApiException("文件不存在")
        val path = record.path ?: throw ApiException("文件不存在")
        val target = File(appProps.uploadPath, path)
        if (!target.exists() || !target.isFile) throw ApiException("文件不存在")
        response.contentType = record.type?.takeIf { it.isNotBlank() } ?: "application/octet-stream"
        val encoded = URLEncoder.encode(record.name ?: "file", StandardCharsets.UTF_8).replace("+", "%20")
        response.setHeader("Content-Disposition", "attachment; filename*=UTF-8''$encoded")
        target.inputStream().use { it.copyTo(response.outputStream) }
        response.outputStream.flush()
    }

    // ========== 存储配置（须在文件通用路由前声明，避免段冲突误判） ==========

    // 分页查询存储配置
    @GetMapping("/config/list")
    @RequiresPermissions(["infra:file-config:query"])
    fun configList(@ModelAttribute query: FileConfigListQuery): Any? {
        val (rows, total) = fileService.configList(query)
        return AjaxResult.page(rows, total)
    }

    // 新增存储配置
    @PostMapping("/config")
    @RequiresPermissions(["infra:file-config:add"])
    @Log(title = "文件存储配置", businessType = BusinessType.INSERT)
    fun addConfig(@RequestBody entity: FileConfigBody): Any? {
        fileService.addConfig(entity)
        return com.qadmin.common.Ok.success()
    }

    // 编辑存储配置
    @PutMapping("/config")
    @RequiresPermissions(["infra:file-config:edit"])
    @Log(title = "文件存储配置", businessType = BusinessType.UPDATE)
    fun updateConfig(@RequestBody entity: FileConfigBody): Any? {
        fileService.updateConfig(entity)
        return com.qadmin.common.Ok.success()
    }

    // 设为主配置
    @PutMapping("/config/{id}/master")
    @RequiresPermissions(["infra:file-config:edit"])
    fun setMaster(@PathVariable id: Int): Any? {
        fileService.setMaster(id)
        return com.qadmin.common.Ok.success()
    }

    // 删除存储配置（批量，物理删除）
    @DeleteMapping("/config/{ids}")
    @RequiresPermissions(["infra:file-config:remove"])
    fun deleteConfig(@PathVariable ids: String): Any? {
        fileService.deleteConfig(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // ========== 文件 ==========

    // 分页查询文件
    @GetMapping("/list")
    @RequiresPermissions(["infra:file:query"])
    fun list(@ModelAttribute query: FileListQuery): Any? {
        val (rows, total) = fileService.fileList(query)
        return AjaxResult.page(rows, total)
    }

    // 批量删除文件（物理删除）
    @DeleteMapping("/{ids}")
    @RequiresPermissions(["infra:file:remove"])
    @Log(title = "文件", businessType = BusinessType.DELETE)
    fun delete(@PathVariable ids: String): Any? {
        fileService.deleteFile(parseIds(ids))
        return com.qadmin.common.Ok.success()
    }

    // 逗号分隔 id 串 → Int 列表（过滤非正整数）
    private fun parseIds(raw: String): List<Int> =
        raw.split(",").mapNotNull { it.trim().toIntOrNull() }.filter { it > 0 }
}
