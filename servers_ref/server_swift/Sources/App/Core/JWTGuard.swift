import Vapor

// 当前登录用户上下文（JWT 守卫注入到 req.storage，受保护端点从此取 userId）
struct AuthedUser {
    let userId: Int
    let tenantId: Int
    let token: String
}

extension Request {
    private struct AuthedUserKey: StorageKey { typealias Value = AuthedUser }
    var authedUser: AuthedUser? {
        get { storage[AuthedUserKey.self] }
        set { storage[AuthedUserKey.self] = newValue }
    }

    // 受保护端点取当前用户（守卫已注入；缺失抛 SESSION_EXPIRED）
    func requireUser() throws -> AuthedUser {
        guard let u = authedUser else { throw bizError("SESSION_EXPIRED", lang: requestLang) }
        return u
    }

    // 操作人用户名（写入 create_by/update_by/审计，对齐 NestJS UserInfoPipe 读 qadmin:admin:name:{userId}）
    func operatorName() async throws -> String {
        try await RedisService.adminName(application.redis, userId: requireUser().userId)
    }
}

// 状态化 JWT 守卫（对齐 NestJS sys_auth.strategy.validate + sys_auth.service.validateToken / C# JwtAuthMiddleware）。
// 校验链：验签+过期 → Redis token 在场 → pv == version → DB 回源复核 del_flag/status/tenant_id → 注入上下文。
// 失败抛 BizError（401 → HTTP 200 信封）。用作受保护路由组的中间件。
struct JWTGuard: AsyncMiddleware {
    let jwt: JWTHelper

    func respond(to req: Request, chainingTo next: AsyncResponder) async throws -> Response {
        try await authorize(req)
        return try await next.respond(to: req)
    }

    func authorize(_ req: Request) async throws {
        let lang = req.requestLang
        guard let auth = req.headers.first(name: "Authorization"),
              auth.hasPrefix("Bearer ") else {
            throw bizError("SESSION_EXPIRED", lang: lang)
        }
        let token = String(auth.dropFirst("Bearer ".count))

        guard let payload = jwt.verify(token) else {
            throw bizError("SESSION_EXPIRED", lang: lang)
        }
        let userId = payload.userId

        // Redis token 在场（单键 == 或 Set 成员）
        let present = try await RedisService.tokenPresent(req.application.redis, userId: userId, token: token)
        if !present { throw bizError("SESSION_EXPIRED", lang: lang) }

        // 密码版本号比对
        guard let version = try await RedisService.version(req.application.redis, userId: userId),
              version == payload.pv else {
            throw bizError("USER_INFO_CHANGED", lang: lang)
        }

        // DB 回源复核（用户被停用/删除/迁移租户后旧 token 失效）
        guard let authRow = try await UserService.findAuthRow(req.sql, userId: userId), authRow.delFlag == "0" else {
            throw bizError("USER_NOT_EXIST", lang: lang)
        }
        if authRow.status != "0" { throw bizError("USER_DISABLED", lang: lang) }
        if authRow.tenantId != payload.tenantId { throw bizError("TENANT_CHANGED", lang: lang) }

        req.authedUser = AuthedUser(userId: userId, tenantId: authRow.tenantId, token: token)
    }
}
