import Vapor

// 租户上下文助手（对齐 NestJS tenant_context/tenant_repository）。
// 多套后端共享 MySQL，RBAC 管理查询须按当前登录用户租户隔离（裸 raw SQL，全局过滤管不到）。
// tenantEnable=false 时整体退化：不追加 tenant 过滤（与 NestJS tenantWhere() 返回 {} 一致）。
extension Request {
    // 当前请求的租户号；tenantEnable 关闭时返回 nil 表示不做隔离
    var currentTenantId: Int? {
        if !Env.shared.tenantEnable { return nil }
        return authedUser?.tenantId
    }
}
