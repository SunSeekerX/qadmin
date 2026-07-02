import Foundation
import SQLKit
import Vapor

// 社交登录服务（OAuth2 配置 CRUD + 授权地址 + 授权码换用户 + 登录/绑定/解绑）。raw SQL，显式列别名。
// 逐字对齐 NestJS sys_social.service.ts。敏感列 client_secret 走「明文落库 + 出参打码」。
// social_client/social_user/social_user_bind 无 tenant_id，不做租户隔离。
enum SocialMgmtService {
    // ===== 构建授权跳转地址 =====
    static func buildAuthorizeUrl(_ req: Request, type: String, redirectUri: String, state: String?) async throws -> String {
        let client = try await getClient(req.sql, type: type)
        var components = URLComponents()
        components.queryItems = [
            URLQueryItem(name: "client_id", value: client.clientId),
            URLQueryItem(name: "redirect_uri", value: redirectUri),
            URLQueryItem(name: "response_type", value: "code"),
            URLQueryItem(name: "scope", value: client.scope),
            URLQueryItem(name: "state", value: state ?? ""),
        ]
        let query = components.percentEncodedQuery ?? ""
        return "\(client.authorizeUrl)?\(query)"
    }

    // ===== 授权码换 token 再取用户信息，upsert 社交用户（标准 OAuth2 流程） =====
    static func exchangeUser(_ req: Request, type: String, code: String, redirectUri: String) async throws -> SocialUserRow {
        let sql = req.sql
        let client = try await getClient(sql, type: type)

        // 1. 授权码换 access_token（application/x-www-form-urlencoded + Accept: application/json）
        var form = URLComponents()
        form.queryItems = [
            URLQueryItem(name: "client_id", value: client.clientId),
            URLQueryItem(name: "client_secret", value: client.clientSecret),
            URLQueryItem(name: "code", value: code),
            URLQueryItem(name: "grant_type", value: "authorization_code"),
            URLQueryItem(name: "redirect_uri", value: redirectUri),
        ]
        let tokenRes = try await req.client.post(URI(string: client.tokenUrl)) { out in
            out.headers.replaceOrAdd(name: .contentType, value: "application/x-www-form-urlencoded")
            out.headers.replaceOrAdd(name: .accept, value: "application/json")
            out.body = ByteBuffer(string: form.percentEncodedQuery ?? "")
        }
        let tokenJson = decodeJson(tokenRes.body)
        guard let accessToken = tokenJson["access_token"] as? String, !accessToken.isEmpty else {
            throw apiError("获取访问令牌失败")
        }

        // 2. 拉用户信息（Bearer access_token）
        let userRes = try await req.client.get(URI(string: client.userInfoUrl)) { out in
            out.headers.replaceOrAdd(name: .authorization, value: "Bearer \(accessToken)")
            out.headers.replaceOrAdd(name: .accept, value: "application/json")
        }
        let userInfo = decodeJson(userRes.body)
        let openid = anyToString(userInfo[client.openidField])
        if openid.isEmpty { throw apiError("获取社交用户标识失败") }
        let nickname = anyToString(userInfo[client.nicknameField])
        let avatar = anyToString(userInfo[client.avatarField])
        let rawInfo = (try? String(decoding: JSONSerialization.data(withJSONObject: userInfo, options: []), as: UTF8.self)) ?? "{}"

        // upsert
        let now = utcNowString()
        let findQuery: SQLQueryString = "SELECT id, client_type AS clientType, openid, nickname, avatar FROM social_user WHERE client_type = \(bind: type) AND openid = \(bind: openid) LIMIT 1"
        if let existing = try await sql.raw(findQuery).first(decoding: SocialUserRow.self) {
            let update: SQLQueryString = "UPDATE social_user SET nickname = \(bind: nickname), avatar = \(bind: avatar), raw_info = \(bind: rawInfo), update_time = \(bind: now) WHERE id = \(bind: existing.id)"
            _ = try await sql.raw(update).all()
            return SocialUserRow(id: existing.id, clientType: type, openid: openid, nickname: nickname, avatar: avatar)
        }
        let insert: SQLQueryString = """
            INSERT INTO social_user (client_type, openid, nickname, avatar, raw_info, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: type), \(bind: openid), \(bind: nickname), \(bind: avatar), \(bind: rawInfo), \(bind: ""), \(bind: ""), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await sql.raw(insert).all()
        let newId = try await lastInsertId(sql)
        return SocialUserRow(id: newId, clientType: type, openid: openid, nickname: nickname, avatar: avatar)
    }

    // ===== 社交登录：换取社交用户并解析其绑定的后台用户编号，未绑定返回 nil =====
    static func resolveLoginUser(_ req: Request, type: String, code: String, redirectUri: String) async throws -> Int? {
        let social = try await exchangeUser(req, type: type, code: code, redirectUri: redirectUri)
        let query: SQLQueryString = "SELECT user_id AS userId FROM social_user_bind WHERE client_type = \(bind: type) AND social_user_id = \(bind: social.id) LIMIT 1"
        return try await req.sql.raw(query).first()?.decode(column: "userId", as: Int.self)
    }

    // ===== 绑定第三方账号到当前用户 =====
    static func bind(_ req: Request, userId: Int, type: String, code: String, redirectUri: String) async throws {
        let sql = req.sql
        let social = try await exchangeUser(req, type: type, code: code, redirectUri: redirectUri)
        let findQuery: SQLQueryString = "SELECT user_id AS userId FROM social_user_bind WHERE client_type = \(bind: type) AND social_user_id = \(bind: social.id) LIMIT 1"
        if let row = try await sql.raw(findQuery).first() {
            let boundUserId = try row.decode(column: "userId", as: Int.self)
            if boundUserId != userId { throw apiError("该社交账号已绑定其他用户") }
            return
        }
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO social_user_bind (user_id, client_type, social_user_id, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: userId), \(bind: type), \(bind: social.id), \(bind: ""), \(bind: ""), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await sql.raw(insert).all()
    }

    // ===== 解绑 =====
    static func unbind(_ req: Request, userId: Int, type: String) async throws {
        let del: SQLQueryString = "DELETE FROM social_user_bind WHERE user_id = \(bind: userId) AND client_type = \(bind: type)"
        _ = try await req.sql.raw(del).all()
    }

    // ===== 我的绑定列表 =====
    static func myBinds(_ req: Request, userId: Int) async throws -> [SysSocialUserBindVO] {
        let query: SQLQueryString = "SELECT id, user_id AS userId, client_type AS clientType, social_user_id AS socialUserId, create_time AS createTime FROM social_user_bind WHERE user_id = \(bind: userId)"
        return try await req.sql.raw(query).all(decoding: SysSocialUserBindVO.self)
    }

    // ========== 客户端配置 ==========

    static func clientList(_ req: Request, _ dto: ReqSysSocialClientList) async throws -> (rows: [SysSocialClientVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE 1 = 1"
        if let name = dto.name, !name.isEmpty { whereFrag += " AND name LIKE \(bind: "%\(name)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM social_client"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = ""
        rowsQuery += clientSelectCols
        rowsQuery += " FROM social_client"
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        var rows = try await sql.raw(rowsQuery).all(decoding: SysSocialClientVO.self)
        for index in rows.indices { rows[index].clientSecret = SensitiveUtil.maskPassword(rows[index].clientSecret) }
        return (rows, total)
    }

    static func findClientById(_ req: Request, id: Int) async throws -> SysSocialClientVO? {
        var query: SQLQueryString = ""
        query += clientSelectCols
        query += " FROM social_client WHERE id = \(bind: id) LIMIT 1"
        guard var row = try await req.sql.raw(query).first(decoding: SysSocialClientVO.self) else { return nil }
        row.clientSecret = SensitiveUtil.maskPassword(row.clientSecret)
        return row
    }

    static func addClient(_ req: Request, _ dto: ReqAddSysSocialClient, operatorName: String) async throws {
        let now = utcNowString()
        let insert: SQLQueryString = """
            INSERT INTO social_client (name, type, client_id, client_secret, authorize_url, token_url, user_info_url, scope,
                   openid_field, nickname_field, avatar_field, status, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.name ?? ""), \(bind: dto.type), \(bind: dto.clientId), \(bind: dto.clientSecret), \(bind: dto.authorizeUrl),
                    \(bind: dto.tokenUrl), \(bind: dto.userInfoUrl), \(bind: dto.scope ?? ""), \(bind: dto.openidField ?? "id"),
                    \(bind: dto.nicknameField ?? "name"), \(bind: dto.avatarField ?? "avatar_url"), \(bind: dto.status ?? "0"),
                    \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: ""))
            """
        _ = try await req.sql.raw(insert).all()
    }

    static func updateClient(_ req: Request, _ dto: ReqAddSysSocialClient, operatorName: String) async throws {
        guard let id = dto.id else { throw apiError("参数错误") }
        let sql = req.sql
        guard let exist = try await findClientRow(sql, id: id) else { throw apiError("客户端配置不存在") }
        // 出参已打码：clientSecret 留空或回传打码值时保持原值不覆盖
        let clientSecret = SensitiveUtil.isMaskedOrEmpty(dto.clientSecret) ? exist.clientSecret : dto.clientSecret
        let update: SQLQueryString = """
            UPDATE social_client SET name = \(bind: dto.name ?? ""), type = \(bind: dto.type), client_id = \(bind: dto.clientId),
                   client_secret = \(bind: clientSecret), authorize_url = \(bind: dto.authorizeUrl), token_url = \(bind: dto.tokenUrl),
                   user_info_url = \(bind: dto.userInfoUrl), scope = \(bind: dto.scope ?? ""), openid_field = \(bind: dto.openidField ?? "id"),
                   nickname_field = \(bind: dto.nicknameField ?? "name"), avatar_field = \(bind: dto.avatarField ?? "avatar_url"),
                   status = \(bind: dto.status ?? "0"), update_by = \(bind: operatorName), update_time = \(bind: utcNowString())
            WHERE id = \(bind: id)
            """
        _ = try await sql.raw(update).all()
    }

    static func deleteClient(_ req: Request, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM social_client WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await req.sql.raw(del).all()
    }

    // ===== 私有辅助 =====

    private static let clientSelectCols: SQLQueryString = """
        SELECT id, name, type, client_id AS clientId, client_secret AS clientSecret, authorize_url AS authorizeUrl,
               token_url AS tokenUrl, user_info_url AS userInfoUrl, scope, openid_field AS openidField,
               nickname_field AS nicknameField, avatar_field AS avatarField, status,
               create_by AS createBy, create_time AS createTime, update_by AS updateBy, update_time AS updateTime, remark
        """

    // 取启用客户端配置（含明文 clientSecret，用于 OAuth2 换取）
    private static func getClient(_ sql: SQLDatabase, type: String) async throws -> SocialClientRow {
        let query: SQLQueryString = """
            SELECT id, type, client_id AS clientId, client_secret AS clientSecret, authorize_url AS authorizeUrl,
                   token_url AS tokenUrl, user_info_url AS userInfoUrl, scope, openid_field AS openidField,
                   nickname_field AS nicknameField, avatar_field AS avatarField
            FROM social_client WHERE type = \(bind: type) AND status = '0' LIMIT 1
            """
        guard let client = try await sql.raw(query).first(decoding: SocialClientRow.self) else {
            throw apiError("社交平台[\(type)]未配置或已停用")
        }
        return client
    }

    // 取客户端（含明文 clientSecret，编辑时保值用）
    private static func findClientRow(_ sql: SQLDatabase, id: Int) async throws -> SocialClientRow? {
        let query: SQLQueryString = """
            SELECT id, type, client_id AS clientId, client_secret AS clientSecret, authorize_url AS authorizeUrl,
                   token_url AS tokenUrl, user_info_url AS userInfoUrl, scope, openid_field AS openidField,
                   nickname_field AS nicknameField, avatar_field AS avatarField
            FROM social_client WHERE id = \(bind: id) LIMIT 1
            """
        return try await sql.raw(query).first(decoding: SocialClientRow.self)
    }

    // 任意 JSON 值转字符串（对齐 NestJS String(userInfo[field] ?? '')）
    private static func anyToString(_ value: Any?) -> String {
        switch value {
        case let s as String: return s
        case let n as Int: return String(n)
        case let n as Double: return String(n)
        case let b as Bool: return b ? "true" : "false"
        default: return ""
        }
    }

    // 解析响应 JSON（失败返回空字典）
    private static func decodeJson(_ body: ByteBuffer?) -> [String: Any] {
        guard var body, let bytes = body.readBytes(length: body.readableBytes),
              let json = try? JSONSerialization.jsonObject(with: Data(bytes)) as? [String: Any] else { return [:] }
        return json
    }
}
