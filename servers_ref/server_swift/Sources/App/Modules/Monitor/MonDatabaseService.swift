import Foundation
import SQLKit
import Vapor

// 数据库自省服务（对齐 NestJS mon_database.service.ts）。INFORMATION_SCHEMA 只读查询。
// 防注入：表名/列名先经 information_schema 校验存在再以 stringLiteral 拼入反引号（校验过的标识符可信）；
// 过滤值/分页参数一律 \(bind:)。全库读（含凭据表），controller 锁超管（RequiresRoles admin）。
enum MonDatabaseService {
    static let limit = 1000

    // ========== 校验（防注入）==========

    private static func validateTableName(_ sql: SQLDatabase, _ tableName: String) async throws -> String {
        let row = try await sql.raw("SELECT TABLE_NAME AS name FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = \(bind: tableName)").first()
        guard let name = try row?.decode(column: "name", as: String.self) else { throw apiError("表不存在") }
        return name
    }

    private static func validateColumnName(_ sql: SQLDatabase, _ tableName: String, _ columnName: String) async throws -> String {
        let row = try await sql.raw("SELECT COLUMN_NAME AS name FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = \(bind: tableName) AND COLUMN_NAME = \(bind: columnName)").first()
        guard let name = try row?.decode(column: "name", as: String.self) else { throw apiError("列不存在") }
        return name
    }

    // ========== 表/列/索引 ==========

    static func getTables(_ sql: SQLDatabase) async throws -> [AnyCodable] {
        try await rowsAsAny(sql.raw("SELECT TABLE_NAME AS tableName, AUTO_INCREMENT AS autoIncrement, UPDATE_TIME AS updateTime, DATA_LENGTH AS dataLength, INDEX_LENGTH AS indexLength, ENGINE AS engine, TABLE_ROWS AS tableRows, TABLE_COMMENT AS tableComment, CREATE_TIME AS createTime FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() ORDER BY TABLE_NAME"))
    }

    static func getColumns(_ sql: SQLDatabase, tableName: String) async throws -> [AnyCodable] {
        let safe = try await validateTableName(sql, tableName)
        return try await rowsAsAny(sql.raw("SELECT COLUMN_NAME AS columnName, COLUMN_TYPE AS columnType, IS_NULLABLE AS isNullable, COLUMN_DEFAULT AS columnDefault, COLUMN_COMMENT AS columnComment, COLUMN_KEY AS columnKey, EXTRA AS extra, ORDINAL_POSITION AS ordinalPosition FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = \(bind: safe) ORDER BY ORDINAL_POSITION"))
    }

    static func getIndexes(_ sql: SQLDatabase, tableName: String) async throws -> [AnyCodable] {
        let safe = try await validateTableName(sql, tableName)
        return try await rowsAsAny(sql.raw(SQLQueryString(stringLiteral: "SHOW INDEX FROM `\(safe)`")))
    }

    // ========== 表数据（分页+排序+过滤）==========

    static func getTableData(_ sql: SQLDatabase, tableName: String, dto: ReqMonTableData) async throws -> MonTableDataVO {
        let safe = try await validateTableName(sql, tableName)

        var whereFrag: SQLQueryString = ""
        if let col = dto.filterColumn, let val = dto.filterValue, !col.isEmpty, !val.isEmpty {
            let safeCol = try await validateColumnName(sql, safe, col)
            whereFrag = SQLQueryString(stringLiteral: "WHERE `\(safeCol)` ")
            whereFrag += dto.filterMode == "exact" ? "= \(bind: val)" : "LIKE \(bind: "%\(val)%")"
        }

        // ORDER BY：追加主键列兜底稳定排序
        let pkCols = try await primaryKeyColumns(sql, safe)
        var orderClause = ""
        if let orderCol = dto.orderByColumn, !orderCol.isEmpty {
            let safeOrderCol = try await validateColumnName(sql, safe, orderCol)
            let direction = dto.isAsc == "ascending" ? "ASC" : "DESC"
            orderClause = "ORDER BY `\(safeOrderCol)` \(direction)"
            let extra = pkCols.filter { $0 != safeOrderCol }
            if !extra.isEmpty { orderClause += ", " + extra.map { "`\($0)` \(direction)" }.joined(separator: ", ") }
        } else if !pkCols.isEmpty {
            orderClause = "ORDER BY " + pkCols.map { "`\($0)` ASC" }.joined(separator: ", ")
        }

        var countQuery: SQLQueryString = SQLQueryString(stringLiteral: "SELECT COUNT(*) AS total FROM `\(safe)` ")
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "total", as: Int.self) ?? 0

        let take = dto.pageSize ?? limit
        let skip = dto.offset
        var dataQuery: SQLQueryString = SQLQueryString(stringLiteral: "SELECT * FROM `\(safe)` ")
        dataQuery += whereFrag
        dataQuery += SQLQueryString(stringLiteral: " \(orderClause) ")
        dataQuery += "LIMIT \(bind: take) OFFSET \(bind: skip)"
        let rows = try await rowsAsAny(sql.raw(dataQuery))

        var columns: [String] = []
        if let first = rows.first, let dict = first.value as? [String: Any] {
            columns = Array(dict.keys)
        } else {
            let colRows = try await sql.raw("SELECT COLUMN_NAME AS columnName FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = \(bind: safe) ORDER BY ORDINAL_POSITION").all()
            columns = colRows.compactMap { try? $0.decode(column: "columnName", as: String.self) }
        }
        return MonTableDataVO(rows: rows, total: total, columns: columns)
    }

    // ========== 建表语句 ==========

    static func getCreateSql(_ sql: SQLDatabase, tableName: String) async throws -> MonCreateSqlVO {
        let safe = try await validateTableName(sql, tableName)
        let createSql = try await sql.raw(SQLQueryString(stringLiteral: "SHOW CREATE TABLE `\(safe)`")).first()?.decode(column: "Create Table", as: String.self) ?? ""
        return MonCreateSqlVO(tableName: safe, createSql: createSql)
    }

    // ========== 私有 ==========

    private static func primaryKeyColumns(_ sql: SQLDatabase, _ tableName: String) async throws -> [String] {
        let rows = try await sql.raw("SELECT COLUMN_NAME AS name FROM information_schema.KEY_COLUMN_USAGE WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = \(bind: tableName) AND CONSTRAINT_NAME = 'PRIMARY' ORDER BY ORDINAL_POSITION").all()
        return rows.compactMap { try? $0.decode(column: "name", as: String.self) }
    }
}

// 任意结果行 → AnyCodable（动态列类型未知，按 String/Int/Double/null 逐列尝试，对齐前端透传）
func rowsAsAny(_ query: SQLRawBuilder) async throws -> [AnyCodable] {
    let rows = try await query.all()
    return rows.map { row in
        var dict: [String: Any] = [:]
        for col in row.allColumns {
            if (try? row.decodeNil(column: col)) == true { dict[col] = NSNull(); continue }
            if let s = try? row.decode(column: col, as: String.self) { dict[col] = s }
            else if let i = try? row.decode(column: col, as: Int.self) { dict[col] = i }
            else if let d = try? row.decode(column: col, as: Double.self) { dict[col] = d }
            else { dict[col] = NSNull() }
        }
        return AnyCodable(dict)
    }
}

struct MonTableDataVO: Content {
    var rows: [AnyCodable]
    var total: Int
    var columns: [String]
}

struct MonCreateSqlVO: Content {
    var tableName: String
    var createSql: String
}
