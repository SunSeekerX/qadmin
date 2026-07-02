import Foundation
import SQLKit
import Vapor

// API 日志服务：访问日志/错误日志读写 + 过期清理。逐字对齐 NestJS ApiLogService / PHP ApiLogService。
// 日志表 api_access_log/api_error_log 无 BaseEntity、无 tenant_id、无软删；写入由中间件 fire-and-forget。
enum ApiLogService {
    private static let accessCols = """
        id, user_id AS userId, request_method AS requestMethod, request_url AS requestUrl, request_params AS requestParams,
        user_ip AS userIp, user_agent AS userAgent, status, result_code AS resultCode, result_msg AS resultMsg,
        duration, create_time AS createTime
        """
    private static let errorCols = """
        id, user_id AS userId, request_method AS requestMethod, request_url AS requestUrl, request_params AS requestParams,
        user_ip AS userIp, user_agent AS userAgent, exception_name AS exceptionName, exception_message AS exceptionMessage,
        exception_stack_trace AS exceptionStackTrace, process_status AS processStatus, create_time AS createTime
        """

    // ===== 写入（热路径，调用方 fire-and-forget） =====

    static func addAccessLog(_ sql: SQLDatabase, userId: Int, method: String, url: String, params: String,
                             ip: String, ua: String, status: Int, resultCode: Int, resultMsg: String,
                             duration: Int, now: String) async throws {
        let insert: SQLQueryString = """
            INSERT INTO api_access_log (user_id, request_method, request_url, request_params, user_ip, user_agent,
                   status, result_code, result_msg, duration, create_time)
            VALUES (\(bind: userId), \(bind: method), \(bind: url), \(bind: params), \(bind: ip), \(bind: ua),
                    \(bind: status), \(bind: resultCode), \(bind: resultMsg), \(bind: duration), \(bind: now))
            """
        _ = try await sql.raw(insert).all()
    }

    static func addErrorLog(_ sql: SQLDatabase, userId: Int, method: String, url: String, params: String,
                            ip: String, ua: String, exceptionName: String, exceptionMessage: String,
                            exceptionStackTrace: String, now: String) async throws {
        let insert: SQLQueryString = """
            INSERT INTO api_error_log (user_id, request_method, request_url, request_params, user_ip, user_agent,
                   exception_name, exception_message, exception_stack_trace, process_status, create_time)
            VALUES (\(bind: userId), \(bind: method), \(bind: url), \(bind: params), \(bind: ip), \(bind: ua),
                    \(bind: exceptionName), \(bind: exceptionMessage), \(bind: exceptionStackTrace), \(bind: "0"), \(bind: now))
            """
        _ = try await sql.raw(insert).all()
    }

    // ===== 查询 =====

    static func accessList(_ req: Request, _ dto: ReqApiAccessLogList) async throws -> (rows: [ApiAccessLogVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let url = dto.requestUrl, !url.isEmpty { whereFrag += " AND request_url LIKE \(bind: "%\(url)%")" }
        // userId 仅 truthy 时过滤（对齐 NestJS falsy 守卫：userId=0 不过滤）
        if let uid = dto.userId, uid != 0 { whereFrag += " AND user_id = \(bind: uid)" }
        if let begin = dto.params?.beginTime, let utc = BizTime.beginToUtc(begin) { whereFrag += " AND create_time >= \(bind: utc)" }
        if let end = dto.params?.endTime, let utc = BizTime.endToUtc(end) { whereFrag += " AND create_time <= \(bind: utc)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM api_access_log"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = SQLQueryString(stringLiteral: "SELECT \(accessCols) FROM api_access_log")
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY id DESC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: ApiAccessLogVO.self)
        return (rows, total)
    }

    static func errorList(_ req: Request, _ dto: ReqApiErrorLogList) async throws -> (rows: [ApiErrorLogVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let url = dto.requestUrl, !url.isEmpty { whereFrag += " AND request_url LIKE \(bind: "%\(url)%")" }
        if let status = dto.processStatus, !status.isEmpty { whereFrag += " AND process_status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM api_error_log"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = SQLQueryString(stringLiteral: "SELECT \(errorCols) FROM api_error_log")
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY id DESC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: ApiErrorLogVO.self)
        return (rows, total)
    }

    // 更新错误日志处理状态（先查存在性；日志表无 update_time）
    static func updateErrorProcess(_ req: Request, id: Int, processStatus: String) async throws {
        let sql = req.sql
        guard try await sql.raw("SELECT id FROM api_error_log WHERE id = \(bind: id) LIMIT 1").first() != nil else {
            throw apiError("错误日志不存在")
        }
        _ = try await sql.raw("UPDATE api_error_log SET process_status = \(bind: processStatus) WHERE id = \(bind: id)").all()
    }

    // 清空访问日志（无条件 DELETE，非 TRUNCATE，自增不重置）
    static func cleanAccess(_ req: Request) async throws {
        _ = try await req.sql.raw("DELETE FROM api_access_log").all()
    }

    // ===== 清理（cron 用），分批 LIMIT 1000，返回删除条数 =====

    static func cleanAccessBefore(_ sql: SQLDatabase, cutoff: String) async throws -> Int {
        try await deleteBefore(sql, table: "api_access_log", cutoff: cutoff)
    }

    static func cleanErrorBefore(_ sql: SQLDatabase, cutoff: String) async throws -> Int {
        try await deleteBefore(sql, table: "api_error_log", cutoff: cutoff)
    }

    // table 为内部常量表名（非用户输入），cutoff 绑定
    private static func deleteBefore(_ sql: SQLDatabase, table: String, cutoff: String) async throws -> Int {
        var total = 0
        while true {
            // MySQLKit DELETE 不返回 affectedRows，用前置 COUNT 判断本批是否仍满 1000
            var countQuery: SQLQueryString = SQLQueryString(stringLiteral: "SELECT COUNT(*) AS cnt FROM \(table)")
            countQuery += " WHERE create_time < \(bind: cutoff)"
            let cnt = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0
            if cnt == 0 { break }
            var delQuery: SQLQueryString = SQLQueryString(stringLiteral: "DELETE FROM \(table)")
            delQuery += " WHERE create_time < \(bind: cutoff) LIMIT 1000"
            _ = try await sql.raw(delQuery).all()
            let affected = min(cnt, 1000)
            total += affected
            if affected < 1000 { break }
        }
        return total
    }
}
