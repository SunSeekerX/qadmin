import SQLKit
import Vapor

// 邮件服务（账号/模板 CRUD + 日志查询 + 按模板发送）。raw SQL，显式列别名。
// 逐字对齐 NestJS sys_mail.service.ts。敏感列 password 走「明文落库 + 出参打码」（@Sensitive(password)）。
// mail_account/mail_template 无 tenant_id，不做租户隔离。
enum MailMgmtService {
    // ===== 发送：按模板编码发邮件，落发送日志 =====
    static func send(_ req: Request, to: String, templateCode: String, params: [String: String]?) async throws -> SendResult {
        let sql = req.sql
        let tQuery: SQLQueryString = """
            SELECT id, nickname, title, content, account_id AS accountId FROM mail_template
            WHERE code = \(bind: templateCode) AND status = '0' LIMIT 1
            """
        guard let tRow = try await sql.raw(tQuery).first() else { throw apiError("邮件模板不存在或已停用") }
        let templateId = try tRow.decode(column: "id", as: Int.self)
        let accountId = try tRow.decode(column: "accountId", as: Int.self)
        let nickname = (try? tRow.decode(column: "nickname", as: String.self)) ?? ""
        let title = TemplateRender.render((try? tRow.decode(column: "title", as: String.self)) ?? "", params)
        let content = TemplateRender.render((try? tRow.decode(column: "content", as: String.self)) ?? "", params)

        guard let account = try await findAccountRow(sql, id: accountId, onlyEnabled: true) else {
            throw apiError("邮箱账号不存在或已停用")
        }
        let result = MailSender.send(account: account, to: to, subject: title, html: content, nickname: nickname)
        let errorMsg = String((result.error ?? "").prefix(512))
        let insert: SQLQueryString = """
            INSERT INTO mail_log (account_id, template_id, template_code, to_mail, title, content, send_status, error_msg, create_time)
            VALUES (\(bind: accountId), \(bind: templateId), \(bind: templateCode), \(bind: to), \(bind: title), \(bind: content),
                    \(bind: result.success ? "1" : "2"), \(bind: errorMsg), \(bind: utcNowString()))
            """
        _ = try await sql.raw(insert).all()
        return result
    }

    // ========== 账号 ==========

    static func accountList(_ req: Request, _ dto: ReqSysMailAccountList) async throws -> (rows: [SysMailAccountVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let mail = dto.mail, !mail.isEmpty { whereFrag += " AND mail LIKE \(bind: "%\(mail)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM mail_account"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT id, name, mail, username, password, host, port, `ssl`, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM mail_account
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        var rows = try await sql.raw(rowsQuery).all(decoding: SysMailAccountVO.self)
        for index in rows.indices { rows[index].password = SensitiveUtil.maskPassword(rows[index].password) }
        return (rows, total)
    }

    static func accountEnabledList(_ req: Request) async throws -> [SysMailAccountSimpleVO] {
        let query: SQLQueryString = "SELECT id, name, mail FROM mail_account WHERE status = '0' ORDER BY create_time ASC"
        return try await req.sql.raw(query).all(decoding: SysMailAccountSimpleVO.self)
    }

    static func findAccountById(_ req: Request, id: Int) async throws -> SysMailAccountVO? {
        let query: SQLQueryString = """
            SELECT id, name, mail, username, password, host, port, `ssl`, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM mail_account WHERE id = \(bind: id) LIMIT 1
            """
        guard var row = try await req.sql.raw(query).first(decoding: SysMailAccountVO.self) else { return nil }
        row.password = SensitiveUtil.maskPassword(row.password)
        return row
    }

    static func addAccount(_ req: Request, _ dto: ReqAddSysMailAccount, operatorName: String) async throws {
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO mail_account (name, mail, username, password, host, port, `ssl`, status, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.name ?? ""), \(bind: dto.mail), \(bind: dto.username ?? ""), \(bind: dto.password ?? ""),
                    \(bind: dto.host), \(bind: dto.port), \(bind: dto.ssl ?? "1"), \(bind: dto.status ?? "0"),
                    \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await req.sql.raw(insert).all()
    }

    static func updateAccount(_ req: Request, _ dto: ReqAddSysMailAccount, operatorName: String) async throws {
        guard let id = dto.id else { throw apiError("参数错误") }
        let sql = req.sql
        guard let exist = try await findAccountRow(sql, id: id, onlyEnabled: false) else { throw apiError("账号不存在") }
        // 出参已打码：password 留空或回传打码值时保持原值不覆盖
        let password = SensitiveUtil.isMaskedOrEmpty(dto.password) ? exist.password : dto.password!
        let update: SQLQueryString = """
            UPDATE mail_account SET name = \(bind: dto.name ?? ""), mail = \(bind: dto.mail), username = \(bind: dto.username ?? ""),
                   password = \(bind: password), host = \(bind: dto.host), port = \(bind: dto.port), `ssl` = \(bind: dto.ssl ?? "1"),
                   status = \(bind: dto.status ?? "0"), update_by = \(bind: operatorName), update_time = \(bind: utcNowString())
            WHERE id = \(bind: id)
            """
        _ = try await sql.raw(update).all()
    }

    static func deleteAccount(_ req: Request, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM mail_account WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await req.sql.raw(del).all()
    }

    // ========== 模板 ==========

    static func templateList(_ req: Request, _ dto: ReqSysMailTemplateList) async throws -> (rows: [SysMailTemplateVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let code = dto.code, !code.isEmpty { whereFrag += " AND code LIKE \(bind: "%\(code)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM mail_template"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT id, code, name, nickname, title, content, account_id AS accountId, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM mail_template
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysMailTemplateVO.self)
        return (rows, total)
    }

    static func findTemplateById(_ req: Request, id: Int) async throws -> SysMailTemplateVO? {
        let query: SQLQueryString = """
            SELECT id, code, name, nickname, title, content, account_id AS accountId, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM mail_template WHERE id = \(bind: id) LIMIT 1
            """
        return try await req.sql.raw(query).first(decoding: SysMailTemplateVO.self)
    }

    static func addTemplate(_ req: Request, _ dto: ReqAddSysMailTemplate, operatorName: String) async throws {
        let sql = req.sql
        if try await existsTemplateCode(sql, code: dto.code, excludeId: nil) { throw apiError("模板编码已存在") }
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO mail_template (code, name, nickname, title, content, account_id, status, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.code), \(bind: dto.name ?? ""), \(bind: dto.nickname ?? ""), \(bind: dto.title), \(bind: dto.content),
                    \(bind: dto.accountId), \(bind: dto.status ?? "0"), \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await sql.raw(insert).all()
    }

    static func updateTemplate(_ req: Request, _ dto: ReqAddSysMailTemplate, operatorName: String) async throws {
        guard let id = dto.id else { throw apiError("参数错误") }
        let sql = req.sql
        guard try await findTemplateById(req, id: id) != nil else { throw apiError("模板不存在") }
        let update: SQLQueryString = """
            UPDATE mail_template SET code = \(bind: dto.code), name = \(bind: dto.name ?? ""), nickname = \(bind: dto.nickname ?? ""),
                   title = \(bind: dto.title), content = \(bind: dto.content), account_id = \(bind: dto.accountId),
                   status = \(bind: dto.status ?? "0"), update_by = \(bind: operatorName), update_time = \(bind: utcNowString())
            WHERE id = \(bind: id)
            """
        _ = try await sql.raw(update).all()
    }

    static func deleteTemplate(_ req: Request, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM mail_template WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await req.sql.raw(del).all()
    }

    // ========== 日志 ==========

    static func logList(_ req: Request, _ dto: ReqSysMailLogList) async throws -> (rows: [SysMailLogVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let toMail = dto.toMail, !toMail.isEmpty { whereFrag += " AND to_mail LIKE \(bind: "%\(toMail)%")" }
        if let sendStatus = dto.sendStatus, !sendStatus.isEmpty { whereFrag += " AND send_status = \(bind: sendStatus)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM mail_log"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT id, account_id AS accountId, template_id AS templateId, template_code AS templateCode, to_mail AS toMail,
                   title, content, send_status AS sendStatus, error_msg AS errorMsg, create_time AS createTime
            FROM mail_log
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY id DESC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysMailLogVO.self)
        return (rows, total)
    }

    // ===== 私有辅助 =====

    // 取账号发送字段（含明文 password，不打码）
    private static func findAccountRow(_ sql: SQLDatabase, id: Int, onlyEnabled: Bool) async throws -> SysMailAccountVO? {
        var query: SQLQueryString = """
            SELECT id, name, mail, username, password, host, port, `ssl`, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM mail_account WHERE id = \(bind: id)
            """
        if onlyEnabled { query += " AND status = '0'" }
        query += " LIMIT 1"
        return try await sql.raw(query).first(decoding: SysMailAccountVO.self)
    }

    private static func existsTemplateCode(_ sql: SQLDatabase, code: String, excludeId: Int?) async throws -> Bool {
        var query: SQLQueryString = "SELECT id FROM mail_template WHERE code = \(bind: code)"
        if let excludeId { query += " AND id <> \(bind: excludeId)" }
        query += " LIMIT 1"
        return try await sql.raw(query).first() != nil
    }
}
