import Foundation
import SQLKit
import Vapor

// 短信服务（渠道/模板 CRUD + 日志查询 + 按模板发送）。raw SQL，显式列别名。
// 逐字对齐 NestJS sys_sms.service.ts。敏感列 api_key/api_secret 走「明文落库 + 出参打码」。
// sms_channel/sms_template 无 tenant_id，不做租户隔离。
enum SmsMgmtService {
    // ===== 发送：按模板编码发短信，落发送日志 =====
    static func sendSms(_ req: Request, mobile: String, templateCode: String, params: [String: String]?) async throws -> SendResult {
        let sql = req.sql
        let tQuery: SQLQueryString = """
            SELECT id, content, api_template_id AS apiTemplateId, channel_id AS channelId FROM sms_template
            WHERE code = \(bind: templateCode) AND status = '0' LIMIT 1
            """
        guard let tRow = try await sql.raw(tQuery).first() else { throw apiError("短信模板不存在或已停用") }
        let templateId = try tRow.decode(column: "id", as: Int.self)
        let channelId = try tRow.decode(column: "channelId", as: Int.self)
        let apiTemplateId = (try? tRow.decode(column: "apiTemplateId", as: String.self)) ?? ""
        let content = TemplateRender.render((try? tRow.decode(column: "content", as: String.self)) ?? "", params)

        guard let channel = try await findChannelRow(sql, id: channelId, onlyEnabled: true) else {
            throw apiError("短信渠道不存在或已停用")
        }
        let result = await SmsSender.send(req, channel: channel, mobile: mobile, content: content,
                                          apiTemplateId: apiTemplateId, params: params ?? [:])
        let errorMsg = String((result.error ?? "").prefix(512))
        let paramsJson: String? = params.flatMap { try? String(decoding: JSONSerialization.data(withJSONObject: $0, options: [.sortedKeys]), as: UTF8.self) }
        let insert: SQLQueryString = """
            INSERT INTO sms_log (channel_id, template_id, template_code, mobile, content, params, send_status, error_msg, create_time)
            VALUES (\(bind: channelId), \(bind: templateId), \(bind: templateCode), \(bind: mobile), \(bind: content), \(bind: paramsJson),
                    \(bind: result.success ? "1" : "2"), \(bind: errorMsg), \(bind: utcNowString()))
            """
        _ = try await sql.raw(insert).all()
        return result
    }

    // ========== 渠道 ==========

    static func channelList(_ req: Request, _ dto: ReqSysSmsChannelList) async throws -> (rows: [SysSmsChannelVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let signature = dto.signature, !signature.isEmpty { whereFrag += " AND signature LIKE \(bind: "%\(signature)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sms_channel"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT id, signature, code, api_url AS apiUrl, api_key AS apiKey, api_secret AS apiSecret, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM sms_channel
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        var rows = try await sql.raw(rowsQuery).all(decoding: SysSmsChannelVO.self)
        for index in rows.indices {
            rows[index].apiKey = SensitiveUtil.maskPassword(rows[index].apiKey)
            rows[index].apiSecret = SensitiveUtil.maskPassword(rows[index].apiSecret)
        }
        return (rows, total)
    }

    static func channelEnabledList(_ req: Request) async throws -> [SysSmsChannelSimpleVO] {
        let query: SQLQueryString = "SELECT id, signature, code FROM sms_channel WHERE status = '0' ORDER BY create_time ASC"
        return try await req.sql.raw(query).all(decoding: SysSmsChannelSimpleVO.self)
    }

    static func findChannelById(_ req: Request, id: Int) async throws -> SysSmsChannelVO? {
        let query: SQLQueryString = """
            SELECT id, signature, code, api_url AS apiUrl, api_key AS apiKey, api_secret AS apiSecret, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM sms_channel WHERE id = \(bind: id) LIMIT 1
            """
        guard var row = try await req.sql.raw(query).first(decoding: SysSmsChannelVO.self) else { return nil }
        row.apiKey = SensitiveUtil.maskPassword(row.apiKey)
        row.apiSecret = SensitiveUtil.maskPassword(row.apiSecret)
        return row
    }

    static func addChannel(_ req: Request, _ dto: ReqAddSysSmsChannel, operatorName: String) async throws {
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO sms_channel (signature, code, api_url, api_key, api_secret, status, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.signature ?? ""), \(bind: dto.code), \(bind: dto.apiUrl ?? ""), \(bind: dto.apiKey ?? ""), \(bind: dto.apiSecret ?? ""),
                    \(bind: dto.status ?? "0"), \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await req.sql.raw(insert).all()
    }

    static func updateChannel(_ req: Request, _ dto: ReqAddSysSmsChannel, operatorName: String) async throws {
        guard let id = dto.id else { throw apiError("参数错误") }
        let sql = req.sql
        guard let exist = try await findChannelRow(sql, id: id, onlyEnabled: false) else { throw apiError("渠道不存在") }
        // 出参已打码：留空或回传打码值时保持原密钥不覆盖
        let apiKey = SensitiveUtil.isMaskedOrEmpty(dto.apiKey) ? exist.apiKey : dto.apiKey!
        let apiSecret = SensitiveUtil.isMaskedOrEmpty(dto.apiSecret) ? exist.apiSecret : dto.apiSecret!
        let update: SQLQueryString = """
            UPDATE sms_channel SET signature = \(bind: dto.signature ?? ""), code = \(bind: dto.code), api_url = \(bind: dto.apiUrl ?? ""),
                   api_key = \(bind: apiKey), api_secret = \(bind: apiSecret), status = \(bind: dto.status ?? "0"),
                   update_by = \(bind: operatorName), update_time = \(bind: utcNowString())
            WHERE id = \(bind: id)
            """
        _ = try await sql.raw(update).all()
    }

    static func deleteChannel(_ req: Request, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM sms_channel WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await req.sql.raw(del).all()
    }

    // ========== 模板 ==========

    static func templateList(_ req: Request, _ dto: ReqSysSmsTemplateList) async throws -> (rows: [SysSmsTemplateVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let code = dto.code, !code.isEmpty { whereFrag += " AND code LIKE \(bind: "%\(code)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sms_template"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT id, code, name, content, api_template_id AS apiTemplateId, channel_id AS channelId, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM sms_template
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysSmsTemplateVO.self)
        return (rows, total)
    }

    static func findTemplateById(_ req: Request, id: Int) async throws -> SysSmsTemplateVO? {
        let query: SQLQueryString = """
            SELECT id, code, name, content, api_template_id AS apiTemplateId, channel_id AS channelId, status,
                   create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
            FROM sms_template WHERE id = \(bind: id) LIMIT 1
            """
        return try await req.sql.raw(query).first(decoding: SysSmsTemplateVO.self)
    }

    static func addTemplate(_ req: Request, _ dto: ReqAddSysSmsTemplate, operatorName: String) async throws {
        let sql = req.sql
        if try await existsTemplateCode(sql, code: dto.code, excludeId: nil) { throw apiError("模板编码已存在") }
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO sms_template (code, name, content, api_template_id, channel_id, status, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.code), \(bind: dto.name ?? ""), \(bind: dto.content), \(bind: dto.apiTemplateId ?? ""), \(bind: dto.channelId),
                    \(bind: dto.status ?? "0"), \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await sql.raw(insert).all()
    }

    static func updateTemplate(_ req: Request, _ dto: ReqAddSysSmsTemplate, operatorName: String) async throws {
        guard let id = dto.id else { throw apiError("参数错误") }
        let sql = req.sql
        guard try await findTemplateById(req, id: id) != nil else { throw apiError("模板不存在") }
        let update: SQLQueryString = """
            UPDATE sms_template SET code = \(bind: dto.code), name = \(bind: dto.name ?? ""), content = \(bind: dto.content),
                   api_template_id = \(bind: dto.apiTemplateId ?? ""), channel_id = \(bind: dto.channelId), status = \(bind: dto.status ?? "0"),
                   update_by = \(bind: operatorName), update_time = \(bind: utcNowString())
            WHERE id = \(bind: id)
            """
        _ = try await sql.raw(update).all()
    }

    static func deleteTemplate(_ req: Request, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM sms_template WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await req.sql.raw(del).all()
    }

    // ========== 日志 ==========

    static func logList(_ req: Request, _ dto: ReqSysSmsLogList) async throws -> (rows: [SysSmsLogVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let mobile = dto.mobile, !mobile.isEmpty { whereFrag += " AND mobile LIKE \(bind: "%\(mobile)%")" }
        if let sendStatus = dto.sendStatus, !sendStatus.isEmpty { whereFrag += " AND send_status = \(bind: sendStatus)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sms_log"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT id, channel_id AS channelId, template_id AS templateId, template_code AS templateCode, mobile, content, params,
                   send_status AS sendStatus, error_msg AS errorMsg, create_time AS createTime
            FROM sms_log
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY id DESC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysSmsLogVO.self)
        return (rows, total)
    }

    // ===== 私有辅助 =====

    // 取渠道发送字段（含明文 apiKey/apiSecret，不打码）
    private static func findChannelRow(_ sql: SQLDatabase, id: Int, onlyEnabled: Bool) async throws -> SmsChannelRow? {
        var query: SQLQueryString = """
            SELECT id, signature, code, api_url AS apiUrl, api_key AS apiKey, api_secret AS apiSecret
            FROM sms_channel WHERE id = \(bind: id)
            """
        if onlyEnabled { query += " AND status = '0'" }
        query += " LIMIT 1"
        return try await sql.raw(query).first(decoding: SmsChannelRow.self)
    }

    private static func existsTemplateCode(_ sql: SQLDatabase, code: String, excludeId: Int?) async throws -> Bool {
        var query: SQLQueryString = "SELECT id FROM sms_template WHERE code = \(bind: code)"
        if let excludeId { query += " AND id <> \(bind: excludeId)" }
        query += " LIMIT 1"
        return try await sql.raw(query).first() != nil
    }
}
