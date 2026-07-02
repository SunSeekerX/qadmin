import SQLKit
import Vapor

// 租户校验（登录链路）。对齐 NestJS validTenant：不存在/停用/过期拒绝（→ 403）。
// 系统租户 tenant_id=0 不校验（平台超管）。tenantEnable=false 时整体跳过。
enum TenantService {
    static func validTenant(_ sql: SQLDatabase, tenantId: Int, lang: String) async throws {
        if !Env.shared.tenantEnable { return }
        if tenantId == 0 { return }
        let query: SQLQueryString = """
            SELECT tenant_id AS tenantId, name, status, expire_time AS expireTime, del_flag AS delFlag
            FROM sys_tenant WHERE tenant_id = \(bind: tenantId) AND del_flag = '0' LIMIT 1
            """
        guard let tenant = try await sql.raw(query).first(decoding: SysTenantRow.self) else {
            throw bizError("TENANT_NOT_EXIST", lang: lang)
        }
        if tenant.status != "0" {
            throw bizError("TENANT_DISABLED", lang: lang, args: ["name": tenant.name])
        }
        if let expire = tenant.expireTime, expire < Date() {
            throw bizError("TENANT_EXPIRED", lang: lang, args: ["name": tenant.name])
        }
    }
}
