import SQLKit
import Vapor

// 日志管理服务（操作日志 mon_oper_log + 登录日志 mon_logininfor 的查询/删除/清空）。
// 对齐 NestJS mon_log.service.ts。登录日志的写入在 login 切片完成，此处仅查询管理。
// raw SQL，显式列别名；日期范围按业务时区→UTC（BizTime）。
enum LogService {
    // ========== 操作日志 ==========

    static func operLogList(_ sql: SQLDatabase, _ dto: ReqMonOperLogList) async throws -> (rows: [MonOperLogVO], total: Int) {
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let title = dto.title, !title.isEmpty { whereFrag += " AND title LIKE \(bind: "%\(title)%")" }
        if let operName = dto.operName, !operName.isEmpty { whereFrag += " AND oper_name LIKE \(bind: "%\(operName)%")" }
        if let businessType = dto.businessType, !businessType.isEmpty { whereFrag += " AND business_type = \(bind: businessType)" }
        if let status = dto.status { whereFrag += " AND status = \(bind: status)" }
        if let begin = dto.params?.beginTime, let utc = BizTime.beginToUtc(begin) { whereFrag += " AND oper_time >= \(bind: utc)" }
        if let end = dto.params?.endTime, let utc = BizTime.endToUtc(end) { whereFrag += " AND oper_time <= \(bind: utc)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM mon_oper_log"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT oper_id AS operId, title, business_type AS businessType, method, request_method AS requestMethod,
                   operator_type AS operatorType, oper_name AS operName, dept_name AS deptName, oper_url AS operUrl,
                   oper_ip AS operIp, oper_location AS operLocation, oper_param AS operParam, json_result AS jsonResult,
                   status, errorMsg, oper_time AS operTime
            FROM mon_oper_log
            """
        rowsQuery += whereFrag
        rowsQuery += orderByFrag(column: dto.orderByColumn, isAsc: dto.isAsc, allowed: operLogColumns, defaultFrag: " ORDER BY oper_time DESC")
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: MonOperLogVO.self)
        return (rows, total)
    }

    static func deleteOperLog(_ sql: SQLDatabase, operIds: [Int]) async throws {
        if operIds.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM mon_oper_log WHERE oper_id IN ("
        del += SqlUtil.inList(operIds)
        del += ")"
        _ = try await sql.raw(del).all()
    }

    static func cleanOperLog(_ sql: SQLDatabase) async throws {
        _ = try await sql.raw("DELETE FROM mon_oper_log").all()
    }

    // ========== 登录日志 ==========

    static func logininforList(_ sql: SQLDatabase, _ dto: ReqMonLogininforList) async throws -> (rows: [MonLogininforVO], total: Int) {
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let ipaddr = dto.ipaddr, !ipaddr.isEmpty { whereFrag += " AND ipaddr LIKE \(bind: "%\(ipaddr)%")" }
        if let userName = dto.userName, !userName.isEmpty { whereFrag += " AND user_name LIKE \(bind: "%\(userName)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }
        if let begin = dto.params?.beginTime, let utc = BizTime.beginToUtc(begin) { whereFrag += " AND login_time >= \(bind: utc)" }
        if let end = dto.params?.endTime, let utc = BizTime.endToUtc(end) { whereFrag += " AND login_time <= \(bind: utc)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM mon_logininfor"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT info_id AS infoId, user_name AS userName, ipaddr, login_location AS loginLocation,
                   browser, os, status, msg, login_time AS loginTime, risk_score AS riskScore, risk_detail AS riskDetail
            FROM mon_logininfor
            """
        rowsQuery += whereFrag
        rowsQuery += orderByFrag(column: dto.orderByColumn, isAsc: dto.isAsc, allowed: logininforColumns, defaultFrag: " ORDER BY info_id DESC")
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: MonLogininforVO.self)
        return (rows, total)
    }

    static func deleteLogininfor(_ sql: SQLDatabase, infoIds: [Int]) async throws {
        if infoIds.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM mon_logininfor WHERE info_id IN ("
        del += SqlUtil.inList(infoIds)
        del += ")"
        _ = try await sql.raw(del).all()
    }

    static func cleanLogininfor(_ sql: SQLDatabase) async throws {
        _ = try await sql.raw("DELETE FROM mon_logininfor").all()
    }

    // ========== 私有辅助 ==========

    // 排序列白名单（防 SQL 注入：orderByColumn 来自前端，只放行已知列名）
    private static let operLogColumns: [String: String] = [
        "operId": "oper_id", "operTime": "oper_time", "status": "status", "businessType": "business_type",
    ]
    private static let logininforColumns: [String: String] = [
        "infoId": "info_id", "loginTime": "login_time", "status": "status",
    ]

    // 安全排序片段：列名经白名单映射，方向只取 ASC/DESC，非法回退默认
    private static func orderByFrag(column: String?, isAsc: String?, allowed: [String: String], defaultFrag: String) -> SQLQueryString {
        guard let column, let dbColumn = allowed[column] else {
            return SQLQueryString(stringLiteral: defaultFrag)
        }
        let direction = isAsc == "descending" ? "DESC" : "ASC"
        return SQLQueryString(stringLiteral: " ORDER BY \(dbColumn) \(direction)")
    }
}
