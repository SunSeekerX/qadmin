using SqlSugar;
using QAdmin.Infrastructure.Tenant;
using QAdmin.Modules.System;

namespace QAdmin.Modules.Biz;

// 代理域显式上下文与系统内置 TLS 模板读取规则。
internal static class ProxyTenant
{
    public static int Id => !TenantContext.Enabled ? 0
        : TenantContext.Current ?? throw BizErrors.BizError("TENANT_MISSING");

    public static ISugarQueryable<BizTlsFingerprintProfile> TlsQuery(ISqlSugarClient db, bool sharedBuiltin)
    {
        var query = db.Queryable<BizTlsFingerprintProfile>();
        if (!TenantContext.Enabled || TenantContext.IsIgnore) return query;
        var tenantId = Id;
        return sharedBuiltin
            ? query.Where(t => t.TenantId == tenantId || (t.TenantId == 0 && t.IsBuiltin == 1))
            : query.Where(t => t.TenantId == tenantId);
    }
}
