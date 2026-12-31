using Microsoft.AspNetCore.Authorization;
using QAdmin.Common;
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

    public async Task Invoke(HttpContext ctx, SessionValidator validator, AuthCache cache)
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
            JwtClaims claims;
            try
            {
                claims = await validator.ValidateAsync(token);
            }
            catch (ApiException e)
            {
                await WriteError(ctx, e);
                return;
            }
            var uid = claims.UserId;

            // 载入上下文
            ctx.Items[CurrentUser.KeyUserId] = uid;
            ctx.Items[CurrentUser.KeyToken] = token;
            ctx.Items[typeof(JwtClaims)] = claims;
            ctx.Items[CurrentUser.KeyTenantId] = claims.TenantId;
            ctx.Items[CurrentUser.KeyUserName] = await cache.GetNameAsync(uid) ?? "";
            ctx.Items[CurrentUser.KeyNickName] = await cache.GetNickNameAsync(uid) ?? "";
            ctx.Items[CurrentUser.KeyDeptId] = await cache.GetDeptIdAsync(uid);
            ctx.Items[CurrentUser.KeyDeptName] = await cache.GetDeptNameAsync(uid) ?? "";

            // 当前请求租户号取自 JWT，供 SqlSugar 全局过滤器横切隔离
            if (TenantContext.Enabled) TenantContext.Current = claims.TenantId;

            await _next(ctx);
        }
        finally
        {
            if (TenantContext.Enabled) TenantContext.Current = oldTenant;
        }
    }

    // 鉴权失败：按语义码渲染 msg（当前请求语言）+ 带 errCode，HTTP 200 / body code 401（对齐信封契约）
    private static Task Write401(HttpContext ctx, string bizCode) => WriteError(ctx, BizErrors.BizError(bizCode));

    private static async Task WriteError(HttpContext ctx, ApiException e)
    {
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
