import Vapor

// 平台超管守卫（对齐 NestJS PlatformAdminGuard）：仅系统租户(tenantId=0)可访问租户/套餐管理接口。
// 防租户管理员（本租户内 admin）越权操作平台级资源。挂在 JWTGuard 之后。
// 对齐 NestJS：tenantId !== 0 抛 ApiException('仅平台超级管理员可操作', 403)。
struct PlatformAdminGuard: AsyncMiddleware {
    func respond(to req: Request, chainingTo next: AsyncResponder) async throws -> Response {
        let user = try req.requireUser()
        if user.tenantId != 0 { throw apiError("仅平台超级管理员可操作") }
        return try await next.respond(to: req)
    }
}
