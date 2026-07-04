import Foundation
import Vapor

// ClickHouse 监控服务（对齐 NestJS mon_clickhouse.service.ts 的基础查询部分）。
// 弱依赖：CH 不可用 → getOverview 降级 connected:false；其余查询端点抛 503（不阻塞启动/其他模块）。
// 通过 HTTP 接口查询（FORMAT JSON 取命名列）。schema-snapshot 已真实现；schema-diff/execute-ddl 见 knownGap，返回不支持说明。
final class MonClickHouseService: @unchecked Sendable {
    static let shared = MonClickHouseService()
    private init() {}

    private let limit = 500

    // 注入 client（controller 调用时传入 req.client/req.application.client）
    private var configured: Bool { Env.shared.clickhouseUrl != nil }

    // ========== HTTP 查询封装 ==========

    // 执行 SELECT，FORMAT JSON 返回行（命名列）。CH 不可用抛错（由调用方降级或转 503）。
    private func query(_ client: Client, _ sql: String) async throws -> [[String: AnyCodable]] {
        guard let baseUrl = Env.shared.clickhouseUrl else { throw apiError("ClickHouse 未配置") }
        let db = Env.shared.clickhouseDatabase
        let uri = URI(string: "\(baseUrl)/?database=\(db)&default_format=JSON")
        let res = try await client.post(uri) { out in
            out.headers.add(name: "X-ClickHouse-User", value: Env.shared.clickhouseUser)
            out.headers.add(name: "X-ClickHouse-Key", value: Env.shared.clickhousePassword)
            out.body = ByteBuffer(string: sql)
        }
        guard res.status.code >= 200 && res.status.code < 300, let body = res.body else {
            throw apiError("ClickHouse 查询失败: \(res.status.code)")
        }
        let data = Data(buffer: body)
        let decoded = try JSONDecoder().decode(ChJsonResponse.self, from: data)
        return decoded.data
    }

    // 执行非 SELECT 语句（DDL/command）
    private func command(_ client: Client, _ sql: String) async throws {
        guard let baseUrl = Env.shared.clickhouseUrl else { throw apiError("ClickHouse 未配置") }
        let db = Env.shared.clickhouseDatabase
        let uri = URI(string: "\(baseUrl)/?database=\(db)")
        let res = try await client.post(uri) { out in
            out.headers.add(name: "X-ClickHouse-User", value: Env.shared.clickhouseUser)
            out.headers.add(name: "X-ClickHouse-Key", value: Env.shared.clickhousePassword)
            out.body = ByteBuffer(string: sql)
        }
        guard res.status.code >= 200 && res.status.code < 300 else { throw apiError("ClickHouse 执行失败: \(res.status.code)") }
    }

    // 字符串转义（CH 字符串字面量，单引号转义；仅用于已白名单校验过的标识符场景的值）
    private func esc(_ s: String) -> String { s.replacingOccurrences(of: "'", with: "\\'") }

    // ========== 校验（防注入）==========

    private func validateTableName(_ client: Client, _ tableName: String) async throws -> String {
        let rows = try await query(client, "SELECT name FROM system.tables WHERE database = currentDatabase() AND name = '\(esc(tableName))'")
        guard let name = rows.first?["name"]?.value as? String else { throw apiError("表不存在") }
        return name
    }

    private func validateColumnName(_ client: Client, _ tableName: String, _ columnName: String) async throws -> String {
        let rows = try await query(client, "SELECT name FROM system.columns WHERE database = currentDatabase() AND table = '\(esc(tableName))' AND name = '\(esc(columnName))'")
        guard let name = rows.first?["name"]?.value as? String else { throw apiError("列不存在") }
        return name
    }

    // ========== Dashboard 概览（弱依赖降级）==========

    func getOverview(_ client: Client) async -> ChOverviewVO {
        guard configured else { return ChOverviewVO.disconnected() }
        do {
            let meta = try await query(client, "SELECT version() AS version, toString(uptime()) AS uptime, currentDatabase() AS db")
            let parts = try await query(client, "SELECT table AS tableName, sum(rows) AS rows, sum(bytes_on_disk) AS bytes FROM system.parts WHERE database = currentDatabase() AND active = 1 GROUP BY table ORDER BY bytes DESC")
            let totalRows = parts.reduce(0) { $0 + chInt($1["rows"]) }
            let totalBytes = parts.reduce(0) { $0 + chInt($1["bytes"]) }
            let uptimeSec = chInt(meta.first?["uptime"])
            let days = uptimeSec / 86400, hours = (uptimeSec % 86400) / 3600, minutes = (uptimeSec % 3600) / 60
            let topTables = parts.prefix(5).map { ChTopTable(tableName: chStr($0["tableName"]), rows: chInt($0["rows"]), bytes: chInt($0["bytes"])) }
            return ChOverviewVO(
                connected: true,
                version: chStr(meta.first?["version"]),
                database: chStr(meta.first?["db"]),
                uptime: "\(days)天\(hours)小时\(minutes)分钟",
                tableCount: parts.count, totalRows: totalRows, totalBytes: totalBytes, topTables: Array(topTables)
            )
        } catch {
            Logger(label: "clickhouse").warning("概览采集失败: \(error)")
            return ChOverviewVO.disconnected()
        }
    }

    // ========== 表/列/数据/建表（CH 不可用抛 503）==========

    func getTables(_ client: Client) async throws -> [AnyCodable] {
        try requireConfigured()
        let tables = try await query(client, "SELECT name AS tableName, engine, total_rows AS totalRows, total_bytes AS totalBytes, partition_key AS partitionKey, sorting_key AS sortingKey, primary_key AS primaryKey, metadata_modification_time AS metadataModificationTime FROM system.tables WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View') ORDER BY name")
        let parts = try await query(client, "SELECT table AS tableName, count() AS partitionCount, sum(rows) AS activeRows, sum(bytes_on_disk) AS diskBytes, min(min_date) AS minDate, max(max_date) AS maxDate FROM system.parts WHERE database = currentDatabase() AND active = 1 GROUP BY table ORDER BY table")
        var partsMap: [String: [String: AnyCodable]] = [:]
        for p in parts { partsMap[chStr(p["tableName"])] = p }
        return tables.map { t in
            var dict: [String: Any] = [:]
            let name = chStr(t["tableName"])
            dict["tableName"] = name
            dict["engine"] = chStr(t["engine"])
            dict["totalRows"] = chInt(t["totalRows"])
            dict["totalBytes"] = chInt(t["totalBytes"])
            dict["partitionKey"] = chStr(t["partitionKey"])
            dict["sortingKey"] = chStr(t["sortingKey"])
            dict["primaryKey"] = chStr(t["primaryKey"])
            dict["metadataModificationTime"] = chStr(t["metadataModificationTime"])
            let p = partsMap[name]
            dict["partitionCount"] = p.map { chInt($0["partitionCount"]) } ?? 0
            dict["activeRows"] = p.map { chInt($0["activeRows"]) } ?? 0
            dict["diskBytes"] = p.map { chInt($0["diskBytes"]) } ?? 0
            dict["minDate"] = p.map { chStr($0["minDate"]) } ?? ""
            dict["maxDate"] = p.map { chStr($0["maxDate"]) } ?? ""
            return AnyCodable(dict)
        }
    }

    func getColumns(_ client: Client, tableName: String) async throws -> [AnyCodable] {
        try requireConfigured()
        let safe = try await validateTableName(client, tableName)
        let rows = try await query(client, "SELECT name AS columnName, type AS columnType, default_kind AS defaultKind, default_expression AS defaultExpression, comment, is_in_sorting_key AS isInSortingKey, is_in_primary_key AS isInPrimaryKey, is_in_partition_key AS isInPartitionKey FROM system.columns WHERE database = currentDatabase() AND table = '\(esc(safe))' ORDER BY position")
        return rows.map { AnyCodable($0.mapValues { $0.value }) }
    }

    func getTableData(_ client: Client, tableName: String, dto: ReqChTableData) async throws -> MonTableDataVO {
        try requireConfigured()
        let safe = try await validateTableName(client, tableName)
        let info = try await query(client, "SELECT sorting_key AS sortingKey FROM system.tables WHERE database = currentDatabase() AND name = '\(esc(safe))'")
        let sortingKey = chStr(info.first?["sortingKey"])

        var whereClause = ""
        if let col = dto.filterColumn, let val = dto.filterValue, !col.isEmpty, !val.isEmpty {
            let safeCol = try await validateColumnName(client, safe, col)
            whereClause = dto.filterMode == "exact"
                ? "WHERE `\(safeCol)` = '\(esc(val))'"
                : "WHERE toString(`\(safeCol)`) LIKE '%\(esc(val))%'"
        }
        var orderClause = ""
        if let orderCol = dto.orderByColumn, !orderCol.isEmpty {
            let safeOrderCol = try await validateColumnName(client, safe, orderCol)
            orderClause = "ORDER BY `\(safeOrderCol)` \(dto.isAsc == "ascending" ? "ASC" : "DESC")"
        } else if !sortingKey.isEmpty {
            orderClause = "ORDER BY \(sortingKey)"
        }
        let take = dto.pageSize ?? limit
        let skip = dto.offset
        let countRows = try await query(client, "SELECT count() AS total FROM `\(safe)` \(whereClause)")
        let total = chInt(countRows.first?["total"])
        let dataRows = try await query(client, "SELECT * FROM `\(safe)` \(whereClause) \(orderClause) LIMIT \(take) OFFSET \(skip)")
        let rows = dataRows.map { AnyCodable($0.mapValues { $0.value }) }
        var columns: [String] = []
        if let first = dataRows.first { columns = Array(first.keys) }
        else {
            let colRows = try await query(client, "SELECT name AS columnName FROM system.columns WHERE database = currentDatabase() AND table = '\(esc(safe))' ORDER BY position")
            columns = colRows.map { chStr($0["columnName"]) }
        }
        return MonTableDataVO(rows: rows, total: total, columns: columns)
    }

    func getCreateSql(_ client: Client, tableName: String) async throws -> MonCreateSqlVO {
        try requireConfigured()
        let safe = try await validateTableName(client, tableName)
        let rows = try await query(client, "SHOW CREATE TABLE `\(safe)`")
        let createSql = (rows.first?["statement"]?.value as? String) ?? (rows.first.flatMap { $0.values.first?.value as? String }) ?? ""
        return MonCreateSqlVO(tableName: safe, createSql: createSql)
    }

    // ========== DDL 文件 ==========

    func getDdlContent() throws -> ChDdlContentVO {
        let content = try readDdlFile()
        return ChDdlContentVO(content: content, database: Env.shared.clickhouseDatabase)
    }

    private func readDdlFile() throws -> String {
        let dir = Env.shared.clickhouseDdlDir ?? defaultDdlDir()
        let path = "\(dir)/clickhouse_ddl.sql"
        guard let raw = try? String(contentsOfFile: path, encoding: .utf8) else { throw apiError("clickhouse_ddl.sql 文件不存在") }
        return raw.replacingOccurrences(of: "__DB__", with: Env.shared.clickhouseDatabase)
    }

    private func defaultDdlDir() -> String {
        // server_swift 在 servers_ref/ 下，相对 cwd 多一层 ../（对齐目录分层约定）
        "\(FileManager.default.currentDirectoryPath)/../../server_data/shared/clickhouse"
    }

    // ========== Schema 快照（真实现）==========
    // 对齐 NestJS getSchemaSnapshot：查 system.tables + system.columns，按表聚合列，正则提取 TTL。
    // CH 不可用时 query 抛错，由 controller 转 503 降级（与其余基础查询同口径）。
    func getSchemaSnapshot(_ client: Client) async throws -> AnyCodable {
        try requireConfigured()
        let tables = try await query(client, """
            SELECT name AS tableName, engine, engine_full AS engineFull, \
            partition_key AS partitionKey, sorting_key AS sortingKey, \
            primary_key AS primaryKey, sampling_key AS samplingKey, \
            create_table_query AS createTableQuery \
            FROM system.tables \
            WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View') \
            ORDER BY name
            """)
        let allColumns = try await query(client, """
            SELECT table AS tableName, name, type, default_kind AS defaultKind, default_expression AS defaultExpression \
            FROM system.columns WHERE database = currentDatabase() \
            ORDER BY table, position
            """)

        // 按 tableName 聚合列（保持 position 顺序）
        var columnsByTable: [String: [[String: Any]]] = [:]
        for col in allColumns {
            let table = chStr(col["tableName"])
            columnsByTable[table, default: []].append([
                "name": chStr(col["name"]),
                "type": chStr(col["type"]),
                "defaultKind": chStr(col["defaultKind"]),
                "defaultExpression": chStr(col["defaultExpression"]),
            ])
        }

        let tableList: [[String: Any]] = tables.map { t in
            let name = chStr(t["tableName"])
            let createSql = chStr(t["createTableQuery"])
            return [
                "tableName": name,
                "engine": chStr(t["engine"]),
                "engineFull": chStr(t["engineFull"]),
                "partitionKey": chStr(t["partitionKey"]),
                "sortingKey": chStr(t["sortingKey"]),
                "primaryKey": chStr(t["primaryKey"]),
                "samplingKey": chStr(t["samplingKey"]),
                "ttlExpression": extractTtl(createSql),
                "columns": columnsByTable[name] ?? [],
                "createTableSql": createSql,
            ]
        }
        return AnyCodable(["database": Env.shared.clickhouseDatabase, "tables": tableList] as [String: Any])
    }

    // 从 create_table_query 提取 TTL 表达式（对齐 NestJS 正则 /TTL\s+(.+?)(?:\s+SETTINGS|\s*$)/i），无匹配返回空串
    private func extractTtl(_ createSql: String) -> String {
        let pattern = "TTL\\s+(.+?)(?:\\s+SETTINGS|\\s*$)"
        guard let regex = try? NSRegularExpression(pattern: pattern, options: [.caseInsensitive, .dotMatchesLineSeparators]) else { return "" }
        let range = NSRange(createSql.startIndex..., in: createSql)
        guard let match = regex.firstMatch(in: createSql, range: range), match.numberOfRanges >= 2,
              let group = Range(match.range(at: 1), in: createSql) else { return "" }
        return createSql[group].trimmingCharacters(in: .whitespacesAndNewlines)
    }

    // ========== schema-diff / execute-ddl（knownGap）==========
    // NestJS 版做完整 DDL 解析 + 列级 diff + 自动补列（951 行）。Swift 端不做复杂 schema-diff/execute-ddl，
    // 返回不支持说明（DDL 仍可由人工执行，见 CLAUDE.md「CH 建表人工执行」）。schema-snapshot 已真实现（见上）。

    func notSupported(_ feature: String) -> AnyCodable {
        AnyCodable(["supported": false, "message": "\(feature) 暂未在 Swift 后端实现，请人工执行 clickhouse_ddl.sql"] as [String: Any])
    }

    private func requireConfigured() throws {
        guard configured else { throw bizError("NOT_FOUND", lang: Env.shared.i18nDefaultLang) }
    }
}

// CH HTTP FORMAT JSON 响应（仅取 data 行）
private struct ChJsonResponse: Decodable {
    var data: [[String: AnyCodable]]
}

// CH 列值取 String/Int 小工具
func chStr(_ v: AnyCodable?) -> String {
    guard let value = v?.value else { return "" }
    if let s = value as? String { return s }
    if let i = value as? Int { return String(i) }
    if let d = value as? Double { return String(d) }
    return ""
}

func chInt(_ v: AnyCodable?) -> Int {
    guard let value = v?.value else { return 0 }
    if let i = value as? Int { return i }
    if let s = value as? String { return Int(s) ?? 0 }
    if let d = value as? Double { return Int(d) }
    return 0
}

// ========== 出参 ==========

struct ChTopTable: Content {
    var tableName: String
    var rows: Int
    var bytes: Int
}

struct ChOverviewVO: Content {
    var connected: Bool
    var version: String
    var database: String
    var uptime: String
    var tableCount: Int
    var totalRows: Int
    var totalBytes: Int
    var topTables: [ChTopTable]

    static func disconnected() -> ChOverviewVO {
        ChOverviewVO(connected: false, version: "", database: "", uptime: "", tableCount: 0, totalRows: 0, totalBytes: 0, topTables: [])
    }
}

struct ChDdlContentVO: Content {
    var content: String
    var database: String
}
