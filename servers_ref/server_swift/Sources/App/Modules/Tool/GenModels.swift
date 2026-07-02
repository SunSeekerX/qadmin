import Vapor

// 代码生成模块 DTO + VO（对齐 NestJS gen.entities.ts/gen.dto.ts、PHP GenService 输出键）。
// 列表查询走 req.query.decode；导入/生成走查询参数 tables/tableName；更新走 JSON body。
// VO 字段 snake→camel 别名在 raw SQL 里显式 AS，时间列 Date? 由 JSONEncoder .iso8601 渲染。

// ========== 查询 DTO ==========

// 已导入生成表列表查询
struct ReqGenTableList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var tableName: String?
    var tableComment: String?
}

// DB 待导入表列表查询
struct ReqDbTableList: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var tableName: String?
    var tableComment: String?
}

// 修改生成配置（表 + 字段）。字段全可选：缺省键不写（对齐 PHP array_key_exists 白名单跳过）
struct ReqUpdateGenTable: Content {
    var tableId: Int
    var tableComment: String?
    var className: String?
    var functionName: String?
    var functionAuthor: String?
    var remark: String?
    var genType: String?
    var genPath: String?
    var moduleName: String?
    var businessName: String?
    var packageName: String?
    var parentMenuId: Int?
    var tplCategory: String?
    var treeCode: String?
    var treeName: String?
    var treeParentCode: String?
    var subTableName: String?
    var subTableFkName: String?
    var columns: [ReqUpdateGenColumn]?
}

// 列配置更新项（缺省键不写）
struct ReqUpdateGenColumn: Content {
    var columnId: Int?
    var columnComment: String?
    var javaType: String?
    var javaField: String?
    var isInsert: String?
    var isEdit: String?
    var isList: String?
    var isQuery: String?
    var isRequired: String?
    var queryType: String?
    var htmlType: String?
    var dictType: String?
    var sort: Int?
}

// ========== VO ==========

// 已导入生成表行（对齐 gen_table，snake→camel）
struct GenTableVO: Content {
    var tableId: Int
    var tableName: String
    var tableComment: String
    var className: String
    var tplCategory: String
    var packageName: String
    var moduleName: String
    var businessName: String
    var functionName: String
    var functionAuthor: String
    var genType: String
    var genPath: String
    var parentMenuId: Int?
    var treeCode: String
    var treeParentCode: String
    var treeName: String
    var subTableName: String
    var subTableFkName: String
    var createBy: String
    var createTime: Date?
    var updateBy: String
    var updateTime: Date?
    var remark: String
    // getInfo 时挂载列；列表查询不带
    var columns: [GenTableColumnVO]?
}

// 生成字段行（对齐 gen_table_column，snake→camel）
struct GenTableColumnVO: Content {
    var columnId: Int
    var tableId: Int
    var columnName: String
    var columnComment: String
    var columnType: String
    var javaType: String
    var javaField: String
    var isPk: String
    var isIncrement: String
    var isRequired: String
    var isInsert: String
    var isEdit: String
    var isList: String
    var isQuery: String
    var queryType: String
    var htmlType: String
    var dictType: String
    var sort: Int
    var createBy: String
    var createTime: Date?
    var updateBy: String
    var updateTime: Date?
    var remark: String
}

// DB 待导入表行（information_schema 投影）
struct DbTableVO: Content {
    var tableName: String
    var tableComment: String?
    var createTime: Date?
}

// 表 + 字段详情响应 data:{ info, rows, tables }（editTable 用）
struct GenInfoVO: Content {
    var info: GenTableVO
    var rows: [GenTableColumnVO]
    var tables: [GenTableVO]
}

// 生成到磁盘响应 data:{ path }
struct GenPathVO: Content {
    var path: String
}
