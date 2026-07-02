import Foundation
import SQLKit
import Vapor

// 随言服务 —— 行为对齐 NestJS modules_biz/isay/isay.service.ts。表 biz_isay。
// list/publicList 按 create_time 降序；publicList 强制 status='0' 且只选 id/content/create_time。
// raw SQL + 显式列别名；无 tenant 隔离。
enum IsayService {
    static func add(_ sql: SQLDatabase, _ dto: ReqAddIsay, operatorName: String) async throws {
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO biz_isay (content, status, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.content), \(bind: dto.status ?? "0"), \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await sql.raw(insert).all()
    }

    static func update(_ sql: SQLDatabase, _ dto: ReqUpdateIsay, operatorName: String) async throws {
        let update: SQLQueryString = """
            UPDATE biz_isay SET content = \(bind: dto.content), status = \(bind: dto.status ?? "0"),
                   update_by = \(bind: operatorName), update_time = \(bind: utcNowString())
            WHERE id = \(bind: dto.id)
            """
        _ = try await sql.raw(update).all()
    }

    static func list(_ sql: SQLDatabase, _ dto: ReqIsayList) async throws -> (rows: [IsayVO], total: Int) {
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }
        if let keyword = dto.keyword, !keyword.isEmpty { whereFrag += " AND content LIKE \(bind: "%\(keyword)%")" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM biz_isay"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT id, content, status, create_by AS createBy, create_time AS createTime,
                   update_by AS updateBy, update_time AS updateTime, remark
            FROM biz_isay
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time DESC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: IsayVO.self)
        return (rows, total)
    }

    // 公开列表：强制 status='0'，只选 id/content/create_time
    static func publicList(_ sql: SQLDatabase, _ dto: ReqIsayList) async throws -> (rows: [IsayPublicVO], total: Int) {
        var whereFrag: SQLQueryString = " WHERE status = \(bind: "0")"
        if let keyword = dto.keyword, !keyword.isEmpty { whereFrag += " AND content LIKE \(bind: "%\(keyword)%")" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM biz_isay"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = "SELECT id, content, create_time AS createTime FROM biz_isay"
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time DESC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: IsayPublicVO.self)
        return (rows, total)
    }

    static func findById(_ sql: SQLDatabase, id: Int) async throws -> IsayVO? {
        let query: SQLQueryString = """
            SELECT id, content, status, create_by AS createBy, create_time AS createTime,
                   update_by AS updateBy, update_time AS updateTime, remark
            FROM biz_isay WHERE id = \(bind: id) LIMIT 1
            """
        return try await sql.raw(query).first(decoding: IsayVO.self)
    }

    static func delete(_ sql: SQLDatabase, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM biz_isay WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await sql.raw(del).all()
    }
}
