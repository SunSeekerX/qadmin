package com.qadmin.modules.tool.gen

import com.qadmin.common.PageQuery

// 已导入生成表列表查询（对齐 NestJS ReqGenTableListDto）
class GenTableListDto : PageQuery() {
    var tableName: String? = null
    var tableComment: String? = null
}

// DB 待导入表列表查询（对齐 NestJS ReqDbTableListDto）
class DbTableListDto : PageQuery() {
    var tableName: String? = null
    var tableComment: String? = null
}

// 修改生成配置（表 + 字段）。columns 内嵌 GenTableColumnEntity（对齐 NestJS UpdateGenTableDto）
class UpdateGenTableDto {
    var tableId: Long? = null
    var tableComment: String? = null
    var className: String? = null
    var functionName: String? = null
    var functionAuthor: String? = null
    var remark: String? = null
    var genType: String? = null
    var genPath: String? = null
    var moduleName: String? = null
    var businessName: String? = null
    var packageName: String? = null
    var parentMenuId: Long? = null
    var tplCategory: String? = null
    var treeCode: String? = null
    var treeName: String? = null
    var treeParentCode: String? = null
    var subTableName: String? = null
    var subTableFkName: String? = null
    var columns: List<GenTableColumnEntity>? = null
}
