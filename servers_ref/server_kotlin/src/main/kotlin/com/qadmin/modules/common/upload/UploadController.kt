package com.qadmin.modules.common.upload

import com.qadmin.common.ApiException
import com.qadmin.common.DataObj
import com.qadmin.common.RequiresPermissions
import com.qadmin.config.AppProps
import org.slf4j.LoggerFactory
import org.springframework.web.bind.annotation.PostMapping
import org.springframework.web.bind.annotation.RequestMapping
import org.springframework.web.bind.annotation.RequestParam
import org.springframework.web.bind.annotation.RestController
import org.springframework.web.multipart.MultipartFile
import java.io.File
import java.time.LocalDate
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import kotlin.random.Random

// 文件上传控制器（对标 NestJS common/upload.controller.ts、Go upload_handler.go）
// 存储：uploadPath/yyyy-MM-dd/<时间戳-随机>-原名；返回 fileName=/upload/日期/文件名（与 WebConfig 静态映射一致）
@RestController
@RequestMapping("/common")
class UploadController(
    private val appProps: AppProps,
) {

    private val log = LoggerFactory.getLogger(javaClass)

    // 单文件上传 POST /common/upload
    @PostMapping("/upload")
    @RequiresPermissions(["common:upload:upload"])
    fun upload(@RequestParam("file") file: MultipartFile?): Any? {
        if (file == null || file.isEmpty) throw ApiException("请选择文件")
        UploadValidator.check(file)
        return save(file)
    }

    // 多文件上传 POST /common/uploads
    @PostMapping("/uploads")
    @RequiresPermissions(["common:upload:upload"])
    fun uploads(@RequestParam("files") files: Array<MultipartFile>?): Any? {
        if (files == null || files.isEmpty()) throw ApiException("请选择文件")
        val valid = files.filter { !it.isEmpty }
        valid.forEach { UploadValidator.check(it) }
        return DataObj.create(valid.map { save(it) })
    }

    // 保存单个文件并返回 {fileName, originalname, mimetype, size}
    private fun save(file: MultipartFile): Map<String, Any?> {
        val dateDir = LocalDate.now(ZoneOffset.UTC).format(DATE_FMT)
        val dir = File(appProps.uploadPath, dateDir)
        if (!dir.exists() && !dir.mkdirs()) throw ApiException("创建目录失败")

        val originalName = file.originalFilename ?: "file"
        val mimetype = file.contentType ?: ""
        // 对齐 NestJS: 无扩展名时用 mimetype subtype 补（image/png -> .png）
        val named = if (originalName.lastIndexOf('.') < 0 && mimetype.isNotBlank()) {
            val subtype = mimetype.substringBefore(';').substringAfter('/', "").trim()
            if (subtype.isNotEmpty()) "$originalName.$subtype" else originalName
        } else {
            originalName
        }
        // 对齐 NestJS: Date.now() + '-' + Math.round(Math.random()*1e9)
        val unique = System.currentTimeMillis().toString() + "-" + Random.nextInt(0, 1_000_000_000)
        val storedName = "$unique-$named"

        try {
            file.transferTo(File(dir, storedName))
        } catch (e: Exception) {
            log.error("保存文件失败 name=$storedName", e)
            throw ApiException("保存文件失败")
        }

        return linkedMapOf(
            "fileName" to "/upload/$dateDir/$storedName",
            "originalname" to originalName,
            "mimetype" to mimetype,
            "size" to file.size,
        )
    }

    companion object {
        private val DATE_FMT = DateTimeFormatter.ofPattern("yyyy-MM-dd")
    }
}
