import Foundation
import SQLKit
import Vapor

// 代码生成服务：information_schema 读结构 → gen_table/gen_table_column 元数据 → 渲染产物。
// 逐字对齐 NestJS gen.service.ts / PHP GenService.php。raw SQL，显式列别名，无 ORM 关系。
enum GenService {
    // gen_table 列别名（排除 version，对齐 NestJS @VersionColumn select:false）
    private static let tableCols = """
        table_id AS tableId, table_name AS tableName, table_comment AS tableComment, class_name AS className,
        tpl_category AS tplCategory, package_name AS packageName, module_name AS moduleName, business_name AS businessName,
        function_name AS functionName, function_author AS functionAuthor, gen_type AS genType, gen_path AS genPath,
        parent_menu_id AS parentMenuId, tree_code AS treeCode, tree_parent_code AS treeParentCode, tree_name AS treeName,
        sub_table_name AS subTableName, sub_table_fk_name AS subTableFkName,
        create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
        """

    private static let columnCols = """
        column_id AS columnId, table_id AS tableId, column_name AS columnName, column_comment AS columnComment,
        column_type AS columnType, java_type AS javaType, java_field AS javaField, is_pk AS isPk,
        is_increment AS isIncrement, is_required AS isRequired, is_insert AS isInsert, is_edit AS isEdit,
        is_list AS isList, is_query AS isQuery, query_type AS queryType, html_type AS htmlType,
        dict_type AS dictType, sort, create_by AS createBy, create_time AS createTime, update_by AS updateBy,
        update_time AS updateTime, remark
        """

    private static var dbName: String { Env.shared.dbDatabase }

    // ========== 已导入表分页 ==========
    static func list(_ req: Request, _ dto: ReqGenTableList) async throws -> (rows: [GenTableVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let name = dto.tableName, !name.isEmpty { whereFrag += " AND table_name LIKE \(bind: "%\(name)%")" }
        if let comment = dto.tableComment, !comment.isEmpty { whereFrag += " AND table_comment LIKE \(bind: "%\(comment)%")" }
        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM gen_table"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0
        var rowsQuery: SQLQueryString = SQLQueryString(stringLiteral: "SELECT \(tableCols) FROM gen_table")
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY table_id DESC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: GenTableVO.self)
        return (rows, total)
    }

    // ========== DB 待导入表（information_schema，手动分页，take 缺省回退 10） ==========
    static func listDbTables(_ req: Request, _ dto: ReqDbTableList) async throws -> (rows: [DbTableVO], total: Int) {
        let sql = req.sql
        var query: SQLQueryString = """
            SELECT table_name AS tableName, table_comment AS tableComment, create_time AS createTime
            FROM information_schema.tables
            WHERE table_schema = \(bind: dbName) AND table_name NOT IN ('gen_table', 'gen_table_column')
            AND table_name NOT IN (SELECT table_name FROM gen_table)
            """
        if let name = dto.tableName, !name.isEmpty { query += " AND table_name LIKE \(bind: "%\(name)%")" }
        if let comment = dto.tableComment, !comment.isEmpty { query += " AND table_comment LIKE \(bind: "%\(comment)%")" }
        query += " ORDER BY create_time DESC"
        let all = try await sql.raw(query).all(decoding: DbTableVO.self)
        let skip = dto.offset
        let take = dto.limit > 0 ? dto.limit : 10
        let end = min(skip + take, all.count)
        let slice = skip < all.count ? Array(all[skip..<end]) : []
        return (slice, all.count)
    }

    // ========== 表 + 字段详情 ==========
    static func getInfo(_ req: Request, tableId: Int) async throws -> GenTableVO {
        let sql = req.sql
        var query: SQLQueryString = SQLQueryString(stringLiteral: "SELECT \(tableCols) FROM gen_table")
        query += " WHERE table_id = \(bind: tableId) LIMIT 1"
        guard var table = try await sql.raw(query).first(decoding: GenTableVO.self) else { throw apiError("生成配置不存在") }
        table.columns = try await findColumns(sql, tableId: tableId)
        return table
    }

    private static func findColumns(_ sql: SQLDatabase, tableId: Int) async throws -> [GenTableColumnVO] {
        var query: SQLQueryString = SQLQueryString(stringLiteral: "SELECT \(columnCols) FROM gen_table_column")
        query += " WHERE table_id = \(bind: tableId) ORDER BY sort ASC"
        return try await sql.raw(query).all(decoding: GenTableColumnVO.self)
    }

    // ========== 导入表（从 DB 读结构，建 gen_table + gen_table_column） ==========
    static func importTables(_ req: Request, tableNames: [String]) async throws {
        let sql = req.sql
        let now = utcNowString()
        for tableName in tableNames {
            let existQuery: SQLQueryString = "SELECT table_id FROM gen_table WHERE table_name = \(bind: tableName) LIMIT 1"
            if try await sql.raw(existQuery).first() != nil { continue }
            let metaQuery: SQLQueryString = "SELECT table_comment AS tableComment FROM information_schema.tables WHERE table_schema = \(bind: dbName) AND table_name = \(bind: tableName)"
            let metaRow = try await sql.raw(metaQuery).first()
            let tableComment = (try? metaRow?.decode(column: "tableComment", as: String.self)).flatMap { $0 } ?? ""
            let businessName = GenUtils.toCamelCase(GenUtils.stripTablePrefix(tableName))
            let className = GenUtils.toPascalCase(GenUtils.stripTablePrefix(tableName))
            let functionName = tableComment.isEmpty ? businessName : tableComment
            let insert: SQLQueryString = """
                INSERT INTO gen_table (table_name, table_comment, class_name, business_name, module_name, function_name,
                       function_author, tpl_category, package_name, gen_type, gen_path, tree_code, tree_parent_code,
                       tree_name, sub_table_name, sub_table_fk_name, create_by, update_by, create_time, update_time, remark)
                VALUES (\(bind: tableName), \(bind: tableComment), \(bind: className), \(bind: businessName), \(bind: "system"),
                        \(bind: functionName), \(bind: ""), \(bind: "crud"), \(bind: ""), \(bind: "0"), \(bind: "/"),
                        \(bind: ""), \(bind: ""), \(bind: ""), \(bind: ""), \(bind: ""), \(bind: ""), \(bind: ""),
                        \(bind: now), \(bind: now), \(bind: ""))
                """
            _ = try await sql.raw(insert).all()
            guard let tableId = try await sql.raw("SELECT table_id FROM gen_table WHERE table_name = \(bind: tableName) LIMIT 1").first()?.decode(column: "table_id", as: Int.self) else { continue }
            let dbCols = try await readDbColumns(sql, tableName: tableName)
            for (idx, col) in dbCols.enumerated() {
                try await insertColumn(sql, tableId: tableId, dbCol: col, sort: idx + 1, now: now)
            }
        }
    }

    // ========== 修改生成配置（表 + 各列，缺省键不写） ==========
    static func update(_ req: Request, _ dto: ReqUpdateGenTable) async throws {
        let sql = req.sql
        guard try await sql.raw("SELECT table_id FROM gen_table WHERE table_id = \(bind: dto.tableId) LIMIT 1").first() != nil else {
            throw apiError("生成配置不存在")
        }
        let now = utcNowString()
        // 表行：白名单字段，仅非 nil 才更新（对齐 PHP array_key_exists 跳过）
        var setFrag: SQLQueryString = "update_time = \(bind: now)"
        if let v = dto.tableComment { setFrag += ", table_comment = \(bind: v)" }
        if let v = dto.className { setFrag += ", class_name = \(bind: v)" }
        if let v = dto.functionName { setFrag += ", function_name = \(bind: v)" }
        if let v = dto.functionAuthor { setFrag += ", function_author = \(bind: v)" }
        if let v = dto.remark { setFrag += ", remark = \(bind: v)" }
        if let v = dto.genType { setFrag += ", gen_type = \(bind: v)" }
        if let v = dto.genPath { setFrag += ", gen_path = \(bind: v)" }
        if let v = dto.moduleName { setFrag += ", module_name = \(bind: v)" }
        if let v = dto.businessName { setFrag += ", business_name = \(bind: v)" }
        if let v = dto.packageName { setFrag += ", package_name = \(bind: v)" }
        if let v = dto.parentMenuId { setFrag += ", parent_menu_id = \(bind: v)" }
        if let v = dto.tplCategory { setFrag += ", tpl_category = \(bind: v)" }
        if let v = dto.treeCode { setFrag += ", tree_code = \(bind: v)" }
        if let v = dto.treeName { setFrag += ", tree_name = \(bind: v)" }
        if let v = dto.treeParentCode { setFrag += ", tree_parent_code = \(bind: v)" }
        if let v = dto.subTableName { setFrag += ", sub_table_name = \(bind: v)" }
        if let v = dto.subTableFkName { setFrag += ", sub_table_fk_name = \(bind: v)" }
        var tableUpdate: SQLQueryString = "UPDATE gen_table SET "
        tableUpdate += setFrag
        tableUpdate += " WHERE table_id = \(bind: dto.tableId)"
        _ = try await sql.raw(tableUpdate).all()
        // 列：逐条 UPDATE（N=列数有界），columnId 为空跳过，缺省键不写
        for col in dto.columns ?? [] {
            guard let columnId = col.columnId else { continue }
            var colSet: SQLQueryString = "update_time = \(bind: now)"
            if let v = col.columnComment { colSet += ", column_comment = \(bind: v)" }
            if let v = col.javaType { colSet += ", java_type = \(bind: v)" }
            if let v = col.javaField { colSet += ", java_field = \(bind: v)" }
            if let v = col.isInsert { colSet += ", is_insert = \(bind: v)" }
            if let v = col.isEdit { colSet += ", is_edit = \(bind: v)" }
            if let v = col.isList { colSet += ", is_list = \(bind: v)" }
            if let v = col.isQuery { colSet += ", is_query = \(bind: v)" }
            if let v = col.isRequired { colSet += ", is_required = \(bind: v)" }
            if let v = col.queryType { colSet += ", query_type = \(bind: v)" }
            if let v = col.htmlType { colSet += ", html_type = \(bind: v)" }
            if let v = col.dictType { colSet += ", dict_type = \(bind: v)" }
            if let v = col.sort { colSet += ", sort = \(bind: v)" }
            var colUpdate: SQLQueryString = "UPDATE gen_table_column SET "
            colUpdate += colSet
            colUpdate += " WHERE column_id = \(bind: columnId)"
            _ = try await sql.raw(colUpdate).all()
        }
    }

    // ========== 删除（表 + 字段，程序级级联） ==========
    static func delete(_ req: Request, tableIds: [Int]) async throws {
        if tableIds.isEmpty { return }
        let sql = req.sql
        var delTable: SQLQueryString = "DELETE FROM gen_table WHERE table_id IN ("
        delTable += SqlUtil.inList(tableIds)
        delTable += ")"
        _ = try await sql.raw(delTable).all()
        var delCol: SQLQueryString = "DELETE FROM gen_table_column WHERE table_id IN ("
        delCol += SqlUtil.inList(tableIds)
        delCol += ")"
        _ = try await sql.raw(delCol).all()
    }

    // ========== 预览：返回 [(相对路径, 源码)]（保持有序） ==========
    static func preview(_ req: Request, tableId: Int) async throws -> [(path: String, content: String)] {
        let table = try await getInfo(req, tableId: tableId)
        return GenTemplates.renderAll(table, table.columns ?? [])
    }

    // ========== 生成到磁盘：gen_type=1 写 genPath(沙箱内)，否则写 codegen-output/<业务名> ==========
    static func genCode(_ req: Request, tableName: String) async throws -> String {
        let sql = req.sql
        var query: SQLQueryString = SQLQueryString(stringLiteral: "SELECT \(tableCols) FROM gen_table")
        query += " WHERE table_name = \(bind: tableName) LIMIT 1"
        guard var table = try await sql.raw(query).first(decoding: GenTableVO.self) else { throw apiError("未导入该表，请先导入") }
        table.columns = try await findColumns(sql, tableId: table.tableId)
        let files = GenTemplates.renderAll(table, table.columns ?? [])
        let outDir = try resolveOutDir(table)
        for file in files {
            let full = (outDir as NSString).appendingPathComponent(file.path)
            let dir = (full as NSString).deletingLastPathComponent
            try FileManager.default.createDirectory(atPath: dir, withIntermediateDirectories: true)
            try file.content.write(toFile: full, atomically: true, encoding: .utf8)
        }
        return outDir
    }

    // 生成输出目录限定在沙箱根(codegen-output)内：禁止绝对路径 / .. 逃逸（防代码生成权限放大为任意路径写文件）
    private static func resolveOutDir(_ table: GenTableVO) throws -> String {
        let cwd = FileManager.default.currentDirectoryPath
        let sandboxRoot = (cwd as NSString).appendingPathComponent("codegen-output")
        let sandboxStandard = (sandboxRoot as NSString).standardizingPath
        var sub: String
        if table.genType == "1" && !table.genPath.isEmpty && table.genPath != "/" {
            sub = table.genPath
            while sub.hasPrefix("/") || sub.hasPrefix("\\") { sub.removeFirst() }
        } else {
            sub = table.businessName.isEmpty ? "gen" : table.businessName
        }
        let outDir = ((sandboxStandard as NSString).appendingPathComponent(sub) as NSString).standardizingPath
        if outDir != sandboxStandard && !outDir.hasPrefix(sandboxStandard + "/") {
            throw apiError("生成路径越界，必须位于 codegen-output 沙箱目录内")
        }
        return outDir
    }

    // ========== 批量生成：多表打包成 zip 字节 ==========
    static func batchGenCode(_ req: Request, tableNames: [String]) async throws -> [UInt8] {
        if tableNames.isEmpty { throw apiError("未选择要生成的表") }
        let sql = req.sql
        var tables: [GenTableVO] = []
        for name in tableNames {
            var query: SQLQueryString = SQLQueryString(stringLiteral: "SELECT \(tableCols) FROM gen_table")
            query += " WHERE table_name = \(bind: name) LIMIT 1"
            if var t = try await sql.raw(query).first(decoding: GenTableVO.self) {
                t.columns = try await findColumns(sql, tableId: t.tableId)
                tables.append(t)
            }
        }
        if tables.isEmpty { throw apiError("未导入所选表，请先导入") }
        var zip = ZipWriter()
        for table in tables {
            for file in GenTemplates.renderAll(table, table.columns ?? []) {
                zip.append(name: file.path, content: file.content)
            }
        }
        return zip.finalize()
    }

    // ========== 同步数据库：新增列补入，删除列移除，已有列配置保留 ==========
    static func synchDb(_ req: Request, tableName: String) async throws {
        let sql = req.sql
        guard let tableId = try await sql.raw("SELECT table_id FROM gen_table WHERE table_name = \(bind: tableName) LIMIT 1").first()?.decode(column: "table_id", as: Int.self) else {
            throw apiError("未导入该表")
        }
        let dbCols = try await readDbColumns(sql, tableName: tableName)
        let existing = try await findColumns(sql, tableId: tableId)
        let existingNames = Set(existing.map { $0.columnName })
        let dbNames = Set(dbCols.map { $0.columnName })
        let now = utcNowString()
        var addIdx = 0
        for col in dbCols where !existingNames.contains(col.columnName ?? "") {
            try await insertColumn(sql, tableId: tableId, dbCol: col, sort: existing.count + addIdx + 1, now: now)
            addIdx += 1
        }
        let removeIds = existing.filter { !dbNames.contains($0.columnName) }.map { $0.columnId }
        if !removeIds.isEmpty {
            var del: SQLQueryString = "DELETE FROM gen_table_column WHERE column_id IN ("
            del += SqlUtil.inList(removeIds)
            del += ")"
            _ = try await sql.raw(del).all()
        }
    }

    // ===== 私有辅助 =====

    // DB 列结构（information_schema）
    private static func readDbColumns(_ sql: SQLDatabase, tableName: String) async throws -> [DbColumnRow] {
        let query: SQLQueryString = """
            SELECT column_name AS columnName, column_comment AS columnComment, column_type AS columnType,
                   is_nullable AS isNullable, column_key AS columnKey, extra AS extra
            FROM information_schema.columns WHERE table_schema = \(bind: dbName) AND table_name = \(bind: tableName) ORDER BY ordinal_position
            """
        return try await sql.raw(query).all(decoding: DbColumnRow.self)
    }

    // DB 列 → gen_table_column 插入（含默认勾选/类型推断），对齐 NestJS buildColumn
    private static func insertColumn(_ sql: SQLDatabase, tableId: Int, dbCol: DbColumnRow, sort: Int, now: String) async throws {
        let columnType = dbCol.columnType ?? ""
        let columnName = dbCol.columnName ?? ""
        let javaType = GenUtils.mysqlToJavaType(columnType)
        let isPk = dbCol.columnKey == "PRI" ? "1" : "0"
        let isBase = GenUtils.isBaseColumn(columnName)
        let isIncrement = (dbCol.extra ?? "").contains("auto_increment") ? "1" : "0"
        let isRequired = (dbCol.isNullable == "NO" && isPk != "1" && !isBase) ? "1" : "0"
        let isInsert = isPk == "1" ? "0" : "1"
        let isEdit = (isPk == "1" || isBase) ? "0" : "1"
        let isList = isBase ? "0" : "1"
        let htmlType = GenUtils.inferHtmlType(columnName, javaType, GenUtils.isTextType(columnType))
        let insert: SQLQueryString = """
            INSERT INTO gen_table_column (table_id, column_name, column_comment, column_type, java_type, java_field,
                   is_pk, is_increment, is_required, is_insert, is_edit, is_list, is_query, query_type, html_type,
                   dict_type, sort, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: tableId), \(bind: columnName), \(bind: dbCol.columnComment ?? ""), \(bind: columnType),
                    \(bind: javaType), \(bind: GenUtils.toCamelCase(columnName)), \(bind: isPk), \(bind: isIncrement),
                    \(bind: isRequired), \(bind: isInsert), \(bind: isEdit), \(bind: isList), \(bind: "0"),
                    \(bind: "EQ"), \(bind: htmlType), \(bind: ""), \(bind: sort), \(bind: ""), \(bind: ""),
                    \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await sql.raw(insert).all()
    }
}

// information_schema.columns 投影行
struct DbColumnRow: Codable {
    var columnName: String?
    var columnComment: String?
    var columnType: String?
    var isNullable: String?
    var columnKey: String?
    var extra: String?
}
