import SQLKit
import Vapor

// 站内信服务（模板 CRUD + 发送 + 我的消息列表/已读/未读数）。raw SQL，显式列别名。
// 逐字对齐 NestJS sys_notify.service.ts。notify_template/notify_message 无 tenant_id，不做租户隔离。
enum NotifyMgmtService {
    // ===== 发送：按模板编码向单个用户发站内信 =====
    static func send(_ req: Request, code: String, userId: Int, params: [String: String]?) async throws {
        let sql = req.sql
        let tQuery: SQLQueryString = """
            SELECT id, nickname, content, type FROM notify_template WHERE code = \(bind: code) AND status = '0' LIMIT 1
            """
        guard let tRow = try await sql.raw(tQuery).first() else { throw apiError("通知模板[\(code)]不存在或已停用") }
        let templateId = try tRow.decode(column: "id", as: Int.self)
        let nickname = (try? tRow.decode(column: "nickname", as: String.self)) ?? ""
        let type = (try? tRow.decode(column: "type", as: String.self)) ?? "system"
        let content = TemplateRender.render((try? tRow.decode(column: "content", as: String.self)) ?? "", params)
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO notify_message (user_id, template_id, template_code, template_nickname, template_content, template_type,
                   read_status, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: userId), \(bind: templateId), \(bind: code), \(bind: nickname), \(bind: content), \(bind: type),
                    '0', \(bind: ""), \(bind: ""), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await sql.raw(insert).all()
    }

    // ========== 模板管理 ==========

    static func templateList(_ req: Request, _ dto: ReqSysNotifyTemplateList) async throws -> (rows: [SysNotifyTemplateVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let name = dto.name, !name.isEmpty { whereFrag += " AND name LIKE \(bind: "%\(name)%")" }
        if let code = dto.code, !code.isEmpty { whereFrag += " AND code LIKE \(bind: "%\(code)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM notify_template"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT id, name, code, nickname, content, type, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM notify_template
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysNotifyTemplateVO.self)
        return (rows, total)
    }

    static func findTemplateById(_ req: Request, id: Int) async throws -> SysNotifyTemplateVO? {
        let query: SQLQueryString = """
            SELECT id, name, code, nickname, content, type, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM notify_template WHERE id = \(bind: id) LIMIT 1
            """
        return try await req.sql.raw(query).first(decoding: SysNotifyTemplateVO.self)
    }

    static func addTemplate(_ req: Request, _ dto: ReqAddSysNotifyTemplate, operatorName: String) async throws {
        let sql = req.sql
        if try await existsTemplateCode(sql, code: dto.code, excludeId: nil) { throw apiError("模板编码已存在") }
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO notify_template (name, code, nickname, content, type, status, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.name), \(bind: dto.code), \(bind: dto.nickname ?? ""), \(bind: dto.content), \(bind: dto.type ?? "system"),
                    \(bind: dto.status ?? "0"), \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await sql.raw(insert).all()
    }

    static func updateTemplate(_ req: Request, _ dto: ReqAddSysNotifyTemplate, operatorName: String) async throws {
        guard let id = dto.id else { throw apiError("参数错误") }
        let sql = req.sql
        guard try await findTemplateById(req, id: id) != nil else { throw apiError("模板不存在") }
        let update: SQLQueryString = """
            UPDATE notify_template SET name = \(bind: dto.name), code = \(bind: dto.code), nickname = \(bind: dto.nickname ?? ""),
                   content = \(bind: dto.content), type = \(bind: dto.type ?? "system"), status = \(bind: dto.status ?? "0"),
                   update_by = \(bind: operatorName), update_time = \(bind: utcNowString())
            WHERE id = \(bind: id)
            """
        _ = try await sql.raw(update).all()
    }

    static func deleteTemplate(_ req: Request, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM notify_template WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await req.sql.raw(del).all()
    }

    // ========== 我的消息 ==========

    static func myList(_ req: Request, userId: Int, _ dto: ReqSysMyMessageList) async throws -> (rows: [SysNotifyMessageVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE user_id = \(bind: userId)"
        if let readStatus = dto.readStatus, !readStatus.isEmpty { whereFrag += " AND read_status = \(bind: readStatus)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM notify_message"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT id, user_id AS userId, template_id AS templateId, template_code AS templateCode, template_nickname AS templateNickname,
                   template_content AS templateContent, template_type AS templateType, read_status AS readStatus,
                   read_time AS readTime, create_time AS createTime
            FROM notify_message
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY id DESC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysNotifyMessageVO.self)
        return (rows, total)
    }

    static func unreadCount(_ req: Request, userId: Int) async throws -> Int {
        let query: SQLQueryString = "SELECT COUNT(*) AS cnt FROM notify_message WHERE user_id = \(bind: userId) AND read_status = '0'"
        return try await req.sql.raw(query).first()?.decode(column: "cnt", as: Int.self) ?? 0
    }

    // 标记已读（仅本人未读消息）
    static func markRead(_ req: Request, userId: Int, ids: [Int]) async throws {
        if ids.isEmpty { return }
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE notify_message SET read_status = '1', read_time = \(bind: now), update_time = \(bind: now) WHERE user_id = \(bind: userId) AND read_status = '0' AND id IN ("
        update += SqlUtil.inList(ids)
        update += ")"
        _ = try await req.sql.raw(update).all()
    }

    // 全部已读
    static func markAllRead(_ req: Request, userId: Int) async throws {
        let now = utcNowString()
        let update: SQLQueryString = "UPDATE notify_message SET read_status = '1', read_time = \(bind: now), update_time = \(bind: now) WHERE user_id = \(bind: userId) AND read_status = '0'"
        _ = try await req.sql.raw(update).all()
    }

    // 删除本人消息
    static func deleteMessage(_ req: Request, userId: Int, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM notify_message WHERE user_id = \(bind: userId) AND id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await req.sql.raw(del).all()
    }

    // ===== 私有辅助 =====

    private static func existsTemplateCode(_ sql: SQLDatabase, code: String, excludeId: Int?) async throws -> Bool {
        var query: SQLQueryString = "SELECT id FROM notify_template WHERE code = \(bind: code)"
        if let excludeId { query += " AND id <> \(bind: excludeId)" }
        query += " LIMIT 1"
        return try await sql.raw(query).first() != nil
    }
}
