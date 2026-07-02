package com.qadmin.modules.infra.file

import com.baomidou.mybatisplus.annotation.IdType
import com.baomidou.mybatisplus.annotation.TableId
import com.baomidou.mybatisplus.annotation.TableField
import com.baomidou.mybatisplus.annotation.TableName
import com.qadmin.common.BaseEntity
import com.fasterxml.jackson.annotation.JsonIgnore
import com.fasterxml.jackson.annotation.JsonProperty

// 文件存储配置（对标 NestJS FileConfig、芋道 infra_file_config）。全局共享，超管管理。
// master 唯一，上传走主配置；config 为存储参数 JSON 字符串字段。物理删除。
@TableName("file_config")
class FileConfigEntity : BaseEntity() {
    @TableId(value = "id", type = IdType.AUTO)
    var id: Int? = null
    var name: String? = ""
    // 存储类型（local 本地 / s3 / ftp / sftp）；本基座先支持 local
    var storage: String? = "local"
    // 存储参数 JSON 字符串（DB 列原样存）；对外 HTTP 走 configObj 对象字段承载，保持与前端/NestJS 契约一致
    @JsonIgnore
    var config: String? = ""
    @TableField(exist = false)
    @JsonProperty("config")
    var configObj: Map<String, Any?> = emptyMap()
    // 是否主配置（0否 1是）
    var master: String? = "0"
}
