package com.qadmin.modules.common.upload

import com.qadmin.common.ApiException
import org.springframework.web.multipart.MultipartFile

// 上传文件校验（对齐 NestJS uploadFileFilter + UPLOAD_MAX_FILE_SIZE）。
// 普通上传(UploadController)与头像上传(UserController.saveAvatar)共用同一白名单，避免两处规则漂移。
object UploadValidator {
    private const val MAX_FILE_SIZE = 20L * 1024 * 1024

    // 扩展名白名单：显式拒绝无扩展名及 html/svg/js 等可执行类型
    private val ALLOWED_EXTS = setOf(
        "jpg", "jpeg", "png", "gif", "webp", "bmp", "ico",
        "pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "csv", "txt", "zip",
    )

    fun check(file: MultipartFile) {
        if (file.size > MAX_FILE_SIZE) throw ApiException("文件大小超过 20MB 限制")
        val name = file.originalFilename ?: ""
        val dot = name.lastIndexOf('.')
        val ext = if (dot >= 0) name.substring(dot + 1).lowercase() else ""
        if (!ALLOWED_EXTS.contains(ext)) throw ApiException("不支持的上传文件类型: ${if (ext.isNotEmpty()) ".$ext" else "无扩展名"}")
    }
}
