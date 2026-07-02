using Microsoft.AspNetCore.Authorization;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Jwt;
using QAdmin.Infrastructure.Redis;
using QAdmin.Infrastructure.Tenant;
using QAdmin.Modules.System;

namespace QAdmin.Middleware;

// 状态化鉴权：解析 JWT → 校验 Redis token 在场 → 校验密码版本号 → 载入用户上下文。
// 公共路由（[AllowAnonymous]）与未匹配端点放行。失败返回 HTTP 401 {code:401,msg}。
public sealed class JwtAuthMiddleware
{
    private readonly RequestDelegate _next;

    public JwtAuthMiddleware(RequestDelegate next) => _next = next;

    public async Task Invoke(HttpContext ctx, JwtService jwt, IConnectionMultiplexer mux, AuthCache cache, ISqlSugarClient sql)
    {
        var oldTenant = TenantContext.Current;
        try
        {
            var endpoint = ctx.GetEndpoint();
            // 方法不匹配时路由生成 405 shim 端点（无 RouteEndpoint/AllowAnonymous），不能当业务端点鉴权，
            // 直接放行让 StatusCodePages 归一为 404（对齐 NestJS：GET 打 POST-only 路由返回 404 而非 401）。
            var is405Shim = endpoint != null && endpoint is not Microsoft.AspNetCore.Routing.RouteEndpoint;
            if (endpoint == null || is405Shim || endpoint.Metadata.GetMetadata<AllowAnonymousAttribute>() != null)
            {
                // 公开路由（登录/注册等）：租户号取自 tenant-id 头
                if (TenantContext.Enabled)
                {
                    var th = ctx.Request.Headers["tenant-id"].FirstOrDefault();
                    TenantContext.Current = int.TryParse(th, out var t) ? t : null;
                }
                await _next(ctx);
                return;
            }

            var auth = ctx.Request.Headers["Authorization"].FirstOrDefault();
            if (string.IsNullOrEmpty(auth) || !auth.StartsWith("Bearer "))
            {
                await Write401(ctx, "SESSION_EXPIRED");
                return;
            }
            var token = auth[7..];
            var claims = jwt.Parse(token);
            if (claims == null)
            {
                await Write401(ctx, "SESSION_EXPIRED");
                return;
            }

            var db = mux.GetDatabase();
            var uid = claims.Value.UserId;

            // 多会话优先 SISMEMBER，否则单会话 GET 比对
            bool present = await db.SetContainsAsync(RedisKeys.AdminTokens(uid), token);
            if (!present)
            {
                var single = await db.StringGetAsync(RedisKeys.AdminToken(uid));
                present = !single.IsNullOrEmpty && single == token;
            }
            if (!present)
            {
                await Write401(ctx, "SESSION_EXPIRED");
                return;
            }

            // 密码版本号
            var ver = await db.StringGetAsync(RedisKeys.AdminVersion(uid));
            if (ver.IsNullOrEmpty || (int)ver != claims.Value.Pv)
            {
                await Write401(ctx, "USER_INFO_CHANGED");
                return;
            }

            // [人工决策-2026-06-29 14:45:33] 每请求回源 DB 复核（对齐 NestJS sys_auth.service.ts validateToken）：
            // 仅校验 Redis token 在场 + 密码版本号不足以撤销会话——用户被停用/删除/迁移租户后，只要密码版本未变旧 token 仍会通过。
            // 忽略租户过滤按 userId 查真实行，复核 del_flag/status/tenant_id（与登录签发的真实 tenant_id 闭环）。
            SysUser? authRow = null;
            await TenantContext.RunIgnoreAsync(async () =>
            {
                authRow = await sql.Queryable<SysUser>().Where(u => u.UserId == (int)uid).FirstAsync();
            });
            if (authRow == null || authRow.DelFlag != "0")
            {
                await Write401(ctx, "USER_NOT_EXIST");
                return;
            }
            if (authRow.Status != "0")
            {
                await Write401(ctx, "USER_DISABLED");
                return;
            }
            if (authRow.TenantId != claims.Value.TenantId)
            {
                await Write401(ctx, "TENANT_CHANGED");
                return;
            }

            // 载入上下文
            ctx.Items[CurrentUser.KeyUserId] = uid;
            ctx.Items[CurrentUser.KeyToken] = token;
            ctx.Items[CurrentUser.KeyTenantId] = claims.Value.TenantId;
            ctx.Items[CurrentUser.KeyUserName] = await cache.GetNameAsync(uid) ?? "";
            ctx.Items[CurrentUser.KeyNickName] = await cache.GetNickNameAsync(uid) ?? "";
            ctx.Items[CurrentUser.KeyDeptId] = await cache.GetDeptIdAsync(uid);
            ctx.Items[CurrentUser.KeyDeptName] = await cache.GetDeptNameAsync(uid) ?? "";

            // 当前请求租户号取自 JWT，供 SqlSugar 全局过滤器横切隔离
            if (TenantContext.Enabled) TenantContext.Current = claims.Value.TenantId;

            await _next(ctx);
        }
        finally
        {
            if (TenantContext.Enabled) TenantContext.Current = oldTenant;
        }
    }

    // 鉴权失败：按语义码渲染 msg（当前请求语言）+ 带 errCode，HTTP 200 / body code 401（对齐信封契约）
    private static async Task Write401(HttpContext ctx, string bizCode)
    {
        var e = BizErrors.BizError(bizCode);
        ctx.Response.StatusCode = e.HttpStatus;
        ctx.Response.ContentType = "application/json; charset=utf-8";
        var body = new System.Text.Json.Nodes.JsonObject
        {
            ["code"] = e.Code,
            ["msg"] = e.Message,
            ["errCode"] = e.BizCode,
        };
        await ctx.Response.WriteAsync(body.ToJsonString());
    }
}
