import Foundation
import SQLKit
import Vapor

// 登录垂直切片编排服务。组合 UserService/MenuService/RedisService/JWTHelper。
// 逐字对齐 NestJS LoginService + sys_auth.service。
struct LoginService {
    let req: Request
    let jwt: JWTHelper

    private var sql: SQLDatabase { req.sql }
    private var lang: String { req.requestLang }

    // 登录：校验租户 → 验证码门控 → 账号密码 → 原子版本号 → 签 JWT → 写 session → getInfo 回填 → 返回 token
    func login(_ body: ReqLogin) async throws -> String {
        let ip = clientIp(req)

        // 租户上下文：tenantEnable 时取 tenant-id 头（缺失抛 TENANT_MISSING），校验租户有效
        var tenantId = 0
        if Env.shared.tenantEnable {
            guard let headerTenant = req.headers.first(name: "tenant-id").flatMap({ Int($0) }) else {
                throw bizError("TENANT_MISSING", lang: lang)
            }
            if let bodyTenant = body.tenantId, bodyTenant != headerTenant {
                throw bizError("TENANT_MISSING", lang: lang)
            }
            try await TenantService.validTenant(sql, tenantId: headerTenant, lang: lang)
            tenantId = headerTenant
        }

        // 验证码门控：失败次数 >= 3 才需验证码（对齐 sys_auth checkCaptchaRequired）
        let attempts = try await RedisService.loginAttempts(req.application.redis, ip: ip)
        if attempts >= 3 {
            let ok = try await RedisService.verifyCaptcha(req.application.redis, uuid: body.uuid, code: body.code)
            if !ok { throw bizError("CAPTCHA_ERROR", lang: lang) }
        }

        // 账号密码校验（失败累加计数，成功清零）
        let user: SysUserRow
        do {
            user = try await validateUser(username: body.username, password: body.password,
                                          tenantId: Env.shared.tenantEnable ? tenantId : nil)
            try await RedisService.resetLoginAttempts(req.application.redis, ip: ip)
        } catch {
            try await RedisService.incrLoginAttempts(req.application.redis, ip: ip)
            throw error
        }

        // 登录成功，签发令牌
        return try await issueToken(user: user)
    }

    // 社交登录签发（对齐 NestJS issueTokenForSocial）：按 userId 取用户后恒按 user.tenantId 签发
    func issueTokenForUserId(userId: Int) async throws -> String {
        guard let user = try await UserService.findById(sql, userId: userId) else {
            throw bizError("USER_NOT_EXIST", lang: lang)
        }
        return try await issueToken(user: user)
    }

    // 校验账号密码（用户名/密码错误均抛 USER_PASSWORD_ERROR，停用已被 status 过滤）
    private func validateUser(username: String, password: String, tenantId: Int?) async throws -> SysUserRow {
        guard let user = try await UserService.findByUserName(sql, userName: username, tenantId: tenantId) else {
            throw bizError("USER_PASSWORD_ERROR", lang: lang)
        }
        guard try Bcrypt.verify(password, created: user.password) else {
            throw bizError("USER_PASSWORD_ERROR", lang: lang)
        }
        return user
    }

    // 发放登录令牌（对齐 issueToken）
    private func issueToken(user: SysUserRow) async throws -> String {
        let ip = clientIp(req)
        try await RedisService.resetLoginAttempts(req.application.redis, ip: ip)

        let sessionId = newSessionId()
        let tenantId = user.tenantId

        // 原子版本号：SET NX + GET
        let pv = try await RedisService.initVersion(req.application.redis, userId: user.userId)

        let info = try await getInfo(userId: user.userId)
        let token = try jwt.sign(userId: user.userId, pv: pv, sid: sessionId, tenantId: tenantId)
        let online = AdminOnlineFields(
            userName: info.user.userName, ipaddr: ip, loginTime: OnlineService.utcTime(offset: 0),
            tokenId: RedisKeys.adminOnlineSession(user.userId, sessionId), deptName: info.user.deptName,
            sessionId: sessionId, jwtToken: token
        )
        guard try await RedisService.writeSession(
            req.application.redis, userId: user.userId, token: token, sid: sessionId, pv: pv,
            online: String(decoding: try JSONEncoder().encode(online), as: UTF8.self),
            allowMultiSession: user.allowMultiSession == 1
        ) else { throw bizError("USER_INFO_CHANGED", lang: lang) }
        return token
    }

    // getInfo：{ user, roles(roleKey[]), permissions(string[]) }，并刷新缓存
    func getInfo(userId: Int) async throws -> GetInfoData {
        guard let user = try await UserService.findById(sql, userId: userId) else {
            throw bizError("USER_INFO_CHANGED", lang: lang)
        }
        let roles = try await UserService.rolesByUserId(sql, userId: userId)
        let roleKeys = roles.map { $0.roleKey }
        let roleIds = roles.map { $0.roleId }

        var permissions: [String] = []
        if !roleKeys.isEmpty {
            if roleKeys.contains("admin") {
                permissions = ["*:*:*"]
            } else {
                permissions = try await MenuService.permissionsByRoles(sql, roleIds: roleIds)
            }
        }

        var deptName = ""
        if let deptId = user.deptDeptId {
            deptName = (try await UserService.deptName(sql, deptId: deptId)) ?? ""
        }

        // 回填缓存（roles 对象数组 JSON，供数据权限/守卫读取）
        let rolesJson = (try? String(data: JSONEncoder().encode(roles), encoding: .utf8) ?? "[]") ?? "[]"
        try await RedisService.cacheUserInfo(
            req.application.redis, userId: userId,
            userName: user.userName, nickName: user.nickName,
            deptId: user.deptDeptId.map { String($0) } ?? "", deptName: deptName,
            permissions: permissions, roleKeys: roleKeys, rolesJson: rolesJson
        )

        let userVO = UserInfoVO(
            userId: user.userId, userName: user.userName, nickName: user.nickName,
            avatar: user.avatar ?? "", deptId: user.deptDeptId, deptName: deptName
        )
        return GetInfoData(user: userVO, roles: roleKeys, permissions: permissions)
    }

    // getRouters：按角色构建菜单树
    func getRouters(userId: Int) async throws -> [RouterVO] {
        guard let _ = try await UserService.findById(sql, userId: userId) else { return [] }
        let roles = try await UserService.rolesByUserId(sql, userId: userId)
        let isAdmin = roles.contains { $0.roleKey == "admin" }
        let roleIds = roles.map { $0.roleId }
        if !isAdmin && roleIds.isEmpty { return [] }
        let menus = try await MenuService.menusForUser(sql, isAdmin: isAdmin, roleIds: roleIds)
        return RouterBuilder.build(menus)
    }

    // 登出：解析 token（不验过期）→ 删 session
    func logout(token: String) async throws {
        guard let payload = jwt.verify(token) ?? decodeIgnoringExpiry(token) else { return }
        try await RedisService.removeSession(
            req.application.redis, userId: payload.userId, token: token, sessionId: payload.sid
        )
    }

    // 登出时即使 token 已过期也要能删 session（JWTKit verify 会校验 exp，这里宽松解析 userId/sid）
    private func decodeIgnoringExpiry(_ token: String) -> QAdminJWTPayload? {
        let parts = token.split(separator: ".")
        guard parts.count == 3 else { return nil }
        let payloadPart = String(parts[1])
        guard let data = base64UrlDecode(payloadPart) else { return nil }
        return try? JSONDecoder().decode(QAdminJWTPayload.self, from: data)
    }

    private func base64UrlDecode(_ s: String) -> Data? {
        var str = s.replacingOccurrences(of: "-", with: "+").replacingOccurrences(of: "_", with: "/")
        while str.count % 4 != 0 { str += "=" }
        return Data(base64Encoded: str)
    }
}

// 取客户端 IP（对齐 NestJS getReqIP：优先 X-Forwarded-For 首段）
func clientIp(_ req: Request) -> String {
    if let xff = req.headers.first(name: "X-Forwarded-For")?.split(separator: ",").first {
        return xff.trimmingCharacters(in: .whitespaces)
    }
    return req.remoteAddress?.ipAddress ?? "unknown"
}

extension Request {
    // 请求语言（LocaleMiddleware 写入 storage；缺省按 Accept-Language 协商）
    var requestLang: String {
        I18nCatalog.resolveLang(headers.first(name: "Accept-Language"))
    }
}
