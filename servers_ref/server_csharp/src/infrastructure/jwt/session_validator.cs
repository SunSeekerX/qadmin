using SqlSugar;
using StackExchange.Redis;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;
using QAdmin.Infrastructure.Tenant;
using QAdmin.Modules.System;

namespace QAdmin.Infrastructure.Jwt;

// HTTP 与 WebSocket 共用会话边界：验签、Redis 登录态、密码版本及用户真实状态。
public sealed class SessionValidator(JwtService jwt, IConnectionMultiplexer mux, ISqlSugarClient sql, TenantService tenants)
{
    public async Task<JwtClaims> ValidateAsync(string token)
    {
        var claims = jwt.Parse(token) ?? throw BizErrors.BizError("SESSION_EXPIRED");
        var db = mux.GetDatabase();
        SysUser? user = null;
        await TenantContext.RunIgnoreAsync(async () =>
        {
            user = await sql.Queryable<SysUser>().Where(u => u.UserId == claims.UserId).FirstAsync();
        });
        if (user == null || user.DelFlag != "0") throw BizErrors.BizError("USER_NOT_EXIST");
        if (user.Status != "0") throw BizErrors.BizError("USER_DISABLED");
        if (user.TenantId != claims.TenantId) throw BizErrors.BizError("TENANT_CHANGED");
        if (TenantContext.Enabled) await tenants.ValidTenantAsync(claims.TenantId);
        var idleExpireAt = await AdminSessions.TouchAsync(db, claims, token);
        if (idleExpireAt == 0) throw BizErrors.BizError("SESSION_EXPIRED");
        if (idleExpireAt < 0) throw BizErrors.BizError("USER_INFO_CHANGED");
        return claims with { IdleExpireAt = idleExpireAt };
    }
}
