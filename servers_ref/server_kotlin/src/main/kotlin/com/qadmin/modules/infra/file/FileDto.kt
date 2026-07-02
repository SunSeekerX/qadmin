package com.qadmin.modules.infra.file

import com.qadmin.common.PageQuery

// 分页查询文件（对齐 NestJS ReqFileListDto，按文件名模糊）
class FileListQuery : PageQuery() {
    var name: String? = null
}

// 分页查询存储配置（对齐 NestJS ReqFileConfigListDto，按配置名模糊）
class FileConfigListQuery : PageQuery() {
    var name: String? = null
}

// 新增/编辑存储配置（对齐前端/NestJS：config 为对象，不是 JSON 字符串）
class FileConfigBody {
    var id: Int? = null
    var name: String? = ""
    var storage: String? = "local"
    var config: Map<String, Any?> = emptyMap()
    var master: String? = "0"
}
