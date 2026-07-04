package com.qadmin.modules.infra.file

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import com.qadmin.config.AppProps
import com.fasterxml.jackson.core.type.TypeReference
import com.fasterxml.jackson.databind.ObjectMapper
import org.slf4j.LoggerFactory
import org.springframework.stereotype.Service
import org.springframework.web.multipart.MultipartFile
import java.io.File
import java.time.LocalDate
import java.time.LocalDateTime
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.util.UUID

// 文件服务（对标 NestJS FileService、芋道 infra file）
// file_config CRUD（config 为 JSON 字符串字段；master 唯一，设主时先清其他）；
// 文件记录分页/删除/上传。上传走主配置，本基座先支持 local：落盘到 app.uploadPath，URL 返回 /upload/...（与 WebConfig 静态映射一致）。
// 审计列由 MetaObjectHandler 自动填充；两表均为物理删除。
@Service
class FileService(
    private val configMapper: FileConfigMapper,
    private val fileMapper: FileRecordMapper,
    private val appProps: AppProps,
    private val objectMapper: ObjectMapper,
) {

    private val log = LoggerFactory.getLogger(javaClass)

    // ========== 文件记录 ==========

    // 取主配置（master='1'），未配置则报错
    fun getMasterConfig(): FileConfigEntity =
        configMapper.selectOne(QueryWrapper<FileConfigEntity>().eq("master", "1").last("limit 1"))
            ?.apply { configObj = parseConfig(config) }
            ?: throw ApiException("未配置主文件存储，请先在文件配置中设置主配置")

    // 上传：走主配置，按日期+UUID 生成 path，落本地存储 + 写文件记录
    // 返回记录用于控制器平铺 id/name/url/size
    fun upload(file: MultipartFile?): FileRecordEntity {
        if (file == null || file.isEmpty) throw ApiException("未接收到上传文件")
        val config = getMasterConfig()
        if (config.storage != "local") throw ApiException("当前仅支持 local 存储类型")

        val originalName = file.originalFilename ?: "file"
        val ext = originalName.substringAfterLast('.', "").let { if (it.isNotBlank()) ".$it" else "" }
        val datePath = LocalDate.now(ZoneOffset.UTC).format(DATE_FMT)
        val storagePath = "$datePath/${UUID.randomUUID().toString().replace("-", "")}$ext"

        // 落盘到 app.uploadPath/<storagePath>
        val target = File(appProps.uploadPath, storagePath)
        val dir = target.parentFile
        if (dir != null && !dir.exists() && !dir.mkdirs()) throw ApiException("创建目录失败")
        try {
            file.transferTo(target)
        } catch (e: Exception) {
            log.error("保存文件失败 path=$storagePath", e)
            throw ApiException("保存文件失败")
        }

        val record = FileRecordEntity()
        record.configId = config.id
        record.name = originalName
        record.path = storagePath
        record.url = "/upload/$storagePath"
        record.type = file.contentType ?: ""
        record.size = file.size.toInt()
        fileMapper.insert(record)
        return record
    }

    // 按 id 查文件记录（下载用）
    fun fileById(id: Int): FileRecordEntity? = fileMapper.selectById(id)

    // 分页查询文件（按文件名模糊，id 倒序，对齐 NestJS order id DESC）
    fun fileList(query: FileListQuery): Pair<List<FileRecordEntity>, Long> {
        val page: Page<FileRecordEntity> = query.toPage()
        val wrapper = QueryWrapper<FileRecordEntity>()
        if (!query.name.isNullOrBlank()) wrapper.like("name", query.name)
        wrapper.orderByDesc("id")
        val result = fileMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 删除文件（先删本地存储文件再删记录；物理删除）
    fun deleteFile(ids: List<Int>) {
        if (ids.isEmpty()) return
        val records = fileMapper.selectBatchIds(ids)
        for (record in records) {
            val path = record.path
            if (!path.isNullOrBlank()) {
                runCatching { File(appProps.uploadPath, path).takeIf { it.exists() }?.delete() }
                    .onFailure { log.error("删除存储文件失败 path=$path", it) }
            }
        }
        fileMapper.deleteByIds(ids)
    }

    // ========== 存储配置 ==========

    // 分页查询存储配置（按配置名模糊，create_time 升序，对齐 NestJS order createTime ASC）
    fun configList(query: FileConfigListQuery): Pair<List<FileConfigEntity>, Long> {
        val page: Page<FileConfigEntity> = query.toPage()
        val wrapper = QueryWrapper<FileConfigEntity>()
        if (!query.name.isNullOrBlank()) wrapper.like("name", query.name)
        wrapper.orderByAsc("create_time")
        val result = configMapper.selectPage(page, wrapper)
        // 出参打码 config 内密钥子键（对齐 NestJS maskConfig）
        result.records.forEach {
            it.configObj = parseConfig(it.config)
            it.configObj = maskConfig(it.configObj)
        }
        return result.records to result.total
    }

    // 新增存储配置（master 缺省为 0）
    fun addConfig(body: FileConfigBody) {
        if (body.storage !in STORAGES) throw ApiException("不支持的存储类型: ${body.storage}")
        if (body.master == "1" && body.storage !in SUPPORTED_MASTER_STORAGES) {
            throw ApiException("当前仅支持 local 存储类型作为主配置")
        }
        val entity = FileConfigEntity()
        entity.id = null
        entity.name = body.name ?: ""
        entity.storage = body.storage
        entity.config = stringifyConfig(body.config)
        entity.configObj = body.config
        entity.master = if (body.master.isNullOrBlank()) "0" else body.master
        configMapper.insert(entity)
    }

    // 修改存储配置
    fun updateConfig(body: FileConfigBody) {
        if (body.storage !in STORAGES) throw ApiException("不支持的存储类型: ${body.storage}")
        if (body.master == "1" && body.storage !in SUPPORTED_MASTER_STORAGES) {
            throw ApiException("当前仅支持 local 存储类型作为主配置")
        }
        val id = body.id ?: throw ApiException("缺少配置主键")
        val exist = configMapper.selectById(id) ?: throw ApiException("存储配置不存在")
        // config 内密钥子键留空/打码值时保持原值不覆盖（对齐 NestJS mergeConfigSecrets）
        val mergedConfig = mergeConfigSecrets(body.config, parseConfig(exist.config))
        val entity = FileConfigEntity()
        entity.id = id
        entity.name = body.name ?: ""
        entity.storage = body.storage
        entity.config = stringifyConfig(mergedConfig)
        entity.configObj = mergedConfig
        entity.master = body.master
        configMapper.updateById(entity)
    }

    // 设为主配置：先清掉其他主标记，再仅设此一个为主（master 唯一，对齐 NestJS setMaster 两步 update）
    fun setMaster(id: Int) {
        val exist = configMapper.selectById(id) ?: throw ApiException("存储配置不存在")
        if (exist.storage !in SUPPORTED_MASTER_STORAGES) throw ApiException("当前仅支持 local 存储类型作为主配置")
        val now = LocalDateTime.now(ZoneOffset.UTC)
        // 清旧主：UPDATE file_config SET master='0' WHERE master='1'（update(null,wrapper) 不走 MetaObjectHandler，手动设 update_time）
        configMapper.update(
            null,
            UpdateWrapper<FileConfigEntity>().eq("master", "1").set("master", "0").set("update_time", now),
        )
        // 设新主
        configMapper.update(
            null,
            UpdateWrapper<FileConfigEntity>().eq("id", id).set("master", "1").set("update_time", now),
        )
    }

    // 删除存储配置（物理删除，批量）
    fun deleteConfig(ids: List<Int>) {
        if (ids.isEmpty()) return
        configMapper.deleteByIds(ids)
    }

    companion object {
        private val DATE_FMT = DateTimeFormatter.ofPattern("yyyy/MM/dd")
        // 存储类型白名单：源头封堵未知值写入共享表（对齐 NestJS @IsIn）
        private val STORAGES = setOf("local", "s3", "ftp", "sftp")
        private val SUPPORTED_MASTER_STORAGES = setOf("local")
    }

    private fun parseConfig(raw: String?): Map<String, Any?> {
        if (raw.isNullOrBlank()) return emptyMap()
        return runCatching { objectMapper.readValue(raw, object : TypeReference<Map<String, Any?>>() {}) }
            .getOrDefault(emptyMap())
    }

    private fun stringifyConfig(config: Map<String, Any?>): String =
        objectMapper.writeValueAsString(config)

    // 出参打码 config 内密钥子键（accessKey/secretKey/password），其余字段可见
    private fun maskConfig(config: Map<String, Any?>): Map<String, Any?> {
        val masked = config.toMutableMap()
        if (masked["accessKey"] != null) masked["accessKey"] = "******"
        if (masked["secretKey"] != null) masked["secretKey"] = "******"
        if (masked["password"] != null) masked["password"] = "******"
        return masked
    }

    // 更新时密钥子键若留空/打码值保持原值不覆盖
    private fun mergeConfigSecrets(incoming: Map<String, Any?>, existing: Map<String, Any?>): Map<String, Any?> {
        val merged = incoming.toMutableMap()
        if (isMaskedOrEmpty(merged["accessKey"]?.toString())) merged["accessKey"] = existing["accessKey"]
        if (isMaskedOrEmpty(merged["secretKey"]?.toString())) merged["secretKey"] = existing["secretKey"]
        if (isMaskedOrEmpty(merged["password"]?.toString())) merged["password"] = existing["password"]
        return merged
    }

    private fun isMaskedOrEmpty(value: String?): Boolean = value.isNullOrEmpty() || value.all { it == '*' }
}
