import Vapor

// 权限/角色守卫（对齐 NestJS guards.ts RolePermissionAuthGuard / C# PermissionFilter）。
// 从 Redis 读 qadmin:admin:permissions:{userId} 与 qadmin:admin:role_keys:{userId}（JSON 数组）判定：
// - god-mode：roleKeys 含 'admin' 或 permissions 含 '*:*:*' 任一 → 放行所有
// - 权限校验：端点声明权限串数组 + 逻辑 OR(some)/AND(every) 匹配 permissionSet
// - 角色校验：同理匹配 roleKeys
// 两缓存皆 nil → 401(登录状态已过期)；权限/角色不足 → '暂无权限访问'(默认 body 500 / HTTP 200)
// 用法：RBAC 路由组每个端点 .grouped(RequiresPermissions(["system:user:query"]))，挂在 JWTGuard 之后。

enum Logical {
    case or
    case and
}

struct RequiresPermissions: AsyncMiddleware {
    let permissions: [String]
    let logical: Logical

    init(_ permissions: [String], logical: Logical = .or) {
        self.permissions = permissions
        self.logical = logical
    }

    func respond(to req: Request, chainingTo next: AsyncResponder) async throws -> Response {
        try await authorize(req)
        return try await next.respond(to: req)
    }

    func authorize(_ req: Request) async throws {
        let lang = req.requestLang
        let userId = try req.requireUser().userId

        // 纯权限校验：1 次 GET permissions（对齐 NestJS 热路径），缺失即会话过期
        guard let permissionList = try await RedisService.permissions(req.application.redis, userId: userId) else {
            throw bizError("SESSION_EXPIRED", lang: lang)
        }
        let permissionSet = Set(permissionList)
        // god-mode：*:*:* 放行（admin 角色登录时 permissions 已被特判为 ['*:*:*']）
        if permissionSet.contains("*:*:*") { return }

        let ok = logical == .or
            ? permissions.contains(where: { permissionSet.contains($0) })
            : permissions.allSatisfy { permissionSet.contains($0) }
        if !ok { throw bizError("FORBIDDEN_ACCESS", lang: lang) }
    }
}

// 角色守卫（对齐 @RequiresRoles）。god-mode 口径与权限一致：roleKeys 含 'admin' 或 permissions 含 '*:*:*' 放行。
struct RequiresRoles: AsyncMiddleware {
    let roles: [String]
    let logical: Logical

    init(_ roles: [String], logical: Logical = .or) {
        self.roles = roles
        self.logical = logical
    }

    func respond(to req: Request, chainingTo next: AsyncResponder) async throws -> Response {
        let lang = req.requestLang
        let userId = try req.requireUser().userId

        // 角色校验需同时看 *:*:* 超权，两者都取（对齐 NestJS needRole 分支）
        let roleKeys = try await RedisService.roleKeys(req.application.redis, userId: userId)
        let permissionList = try await RedisService.permissions(req.application.redis, userId: userId)
        // 两者皆无才算会话过期；只要其一在即可判定 god-mode
        if roleKeys == nil && permissionList == nil { throw bizError("SESSION_EXPIRED", lang: lang) }

        let roleSet = Set(roleKeys ?? [])
        let permissionSet = Set(permissionList ?? [])
        if roleSet.contains("admin") || permissionSet.contains("*:*:*") { return try await next.respond(to: req) }

        let ok = logical == .or
            ? roles.contains(where: { roleSet.contains($0) })
            : roles.allSatisfy { roleSet.contains($0) }
        if !ok { throw bizError("FORBIDDEN_ACCESS", lang: lang) }
        return try await next.respond(to: req)
    }
}
