using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.AspNetCore.Http;
using SqlSugar;
using StackExchange.Redis;
using ClientInfo = QAdmin.Common.ClientInfo;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Entities;
using QAdmin.Infrastructure.Jwt;
using QAdmin.Infrastructure.Redis;
using QAdmin.Modules.System;

namespace QAdmin.Modules.Login;

public sealed class LoginService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;
    private readonly JwtService _jwt;
    private readonly UserService _userService;
    private readonly MenuService _menuService;
    private readonly AppConfig _cfg;

    public LoginService(ISqlSugarClient db, IConnectionMultiplexer mux, JwtService jwt,
        UserService userService, MenuService menuService, AppConfig cfg)
    {
        _db = db; _mux = mux; _jwt = jwt; _userService = userService; _menuService = menuService; _cfg = cfg;
    }

    private IDatabase Redis => _mux.GetDatabase();

    // 签发登录令牌
    public async Task<object> IssueTokenAsync(HttpContext ctx, SysUser user)
    {
        var uid = user.UserId;
        var ip = ClientInfo.GetIp(ctx);
        await Redis.KeyDeleteAsync(RedisKeys.LoginAttempts(ip));

        var sessionId = Guid.NewGuid().ToString("N")[..12];
        // [人工决策-2026-06-29 14:45:33] 多租户全端移植：登录恒按用户真实 tenant_id 签发（原 TenantEnable=false 时写死 0），对齐 NestJS；
        // 配合中间件每请求回源比对 token.tenantId 与 DB 真实租户，跨端 token 互认，且能挡住用户迁移租户后的旧 token
        var tenantId = user.TenantId;

        // 原子版本号：SET NX + GET
        var verRaw = await Redis.ScriptEvaluateAsync(
            "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])",
            new RedisKey[] { RedisKeys.AdminVersion(uid) }, new RedisValue[] { "1" });
        var pv = int.Parse(verRaw.ToString());

        var token = _jwt.Generate(uid, pv, sessionId, tenantId);
        var multi = user.AllowMultiSession == 1 || _cfg.App.IsDemoEnv;
        if (!multi) await AdminSessions.ClearAsync(_mux, uid);
        var tokenKey = multi ? RedisKeys.AdminSessionToken(uid, sessionId) : RedisKeys.AdminToken(uid);
        await Redis.StringSetAsync(tokenKey, token, TimeSpan.FromSeconds(_cfg.App.SessionIdleSeconds));

        await GetInfoAsync(uid);                          // 加载权限缓存
        await WriteLoginLogAndOnlineAsync(ctx, user, sessionId, token); // 登录日志 + 在线记录
        return new { data = new { token } };
    }

    // getInfo：{ user, roles(roleKey[]), permissions(string[]) }，并刷新缓存
    public async Task<object> GetInfoAsync(int userId)
    {
        var user = await _userService.LoadUserWithRelationsAsync(userId)
                   ?? throw BizErrors.BizError("USER_INFO_CHANGED");
        var roleKeys = (user.Roles ?? new()).Select(r => r.RoleKey).ToList();
        var roleIds = (user.Roles ?? new()).Select(r => r.RoleId).ToList();

        List<string> permissions;
        if (roleKeys.Count == 0) permissions = new();
        else if (roleKeys.Contains("admin")) permissions = new() { "*:*:*" };
        else permissions = await _menuService.GetAllPermissionsByRolesAsync(roleIds);

        var deptName = "";
        if (user.DeptId is int dd)
            deptName = await _db.Queryable<SysDept>().Where(d => d.DeptId == dd).Select(d => d.DeptName).FirstAsync() ?? "";

        await Redis.ScriptEvaluateAsync(AdminSessions.CACHE, AdminSessions.CacheKeys(userId), new RedisValue[]
        {
            _cfg.App.SessionIdleSeconds, user.UserName, user.NickName, user.DeptId?.ToString() ?? "", deptName,
            JsonSerializer.Serialize(permissions), JsonSerializer.Serialize(roleKeys), JsonSerializer.Serialize(user.Roles, JsonConfig.Options),
        });

        return new { data = new { permissions, roles = roleKeys, user } };
    }

    // getRouters
    public async Task<List<RouterVo>> GetRoutersAsync(int userId)
    {
        var user = await _userService.LoadUserWithRelationsAsync(userId);
        if (user == null) return new();
        var isAdmin = (user.Roles ?? new()).Any(r => r.RoleKey == "admin");
        var roleIds = (user.Roles ?? new()).Select(r => r.RoleId).ToList();
        if (!isAdmin && roleIds.Count == 0) return new();
        return await _menuService.GetMenuListAsync(isAdmin, roleIds);
    }

    public async Task LogoutAsync(string token)
    {
        var claims = _jwt.Parse(token, validateLifetime: false);
        if (claims == null) return;
        await AdminSessions.RevokeAsync(Redis, claims.Value.UserId, claims.Value.Sid, token);
    }

    private async Task WriteLoginLogAndOnlineAsync(HttpContext ctx, SysUser user, string sessionId, string token)
    {
        var ip = ClientInfo.GetIp(ctx);
        var ua = ctx.Request.Headers["User-Agent"].FirstOrDefault() ?? "";
        var browser = ClientInfo.GetBrowser(ua);
        var os = ClientInfo.GetOs(ua);
        var location = ClientInfo.GetLocation(ip);
        var loginTime = TimeUtil.BizNowString();

        var deptName = "";
        if (user.DeptId is int dd)
            deptName = await _db.Queryable<SysDept>().Where(d => d.DeptId == dd).Select(d => d.DeptName).FirstAsync() ?? "";

        // 登录日志（status 0 成功）：对齐 NestJS 登录链路同步 await，失败应阻断而不是 fire-and-forget 吞掉
        await _db.Insertable(new Logininfor
        {
            UserName = user.UserName, Ipaddr = ip, LoginLocation = location, Browser = browser, Os = os,
            Status = "0", Msg = "登录成功", LoginTime = DateTime.UtcNow,
        }).ExecuteCommandAsync();

        // 在线记录（AdminOnlineFields）
        var onlineKey = RedisKeys.AdminOnlineSession(user.UserId, sessionId);
        var online = new JsonObject
        {
            ["userName"] = user.UserName, ["ipaddr"] = ip, ["loginLocation"] = location,
            ["browser"] = browser, ["os"] = os, ["status"] = "0", ["msg"] = "登录成功",
            ["loginTime"] = loginTime, ["tokenId"] = onlineKey, ["deptName"] = deptName,
            ["sessionId"] = sessionId, ["jwtToken"] = token,
        };
        await Redis.ScriptEvaluateAsync(AdminSessions.ONLINE,
            new RedisKey[] { RedisKeys.AdminToken(user.UserId), RedisKeys.AdminSessionToken(user.UserId, sessionId), onlineKey },
            new RedisValue[] { token, online.ToJsonString() });
    }

    public async Task WriteLoginFailAsync(HttpContext ctx, string userName, string msg)
    {
        var ip = ClientInfo.GetIp(ctx);
        var ua = ctx.Request.Headers["User-Agent"].FirstOrDefault() ?? "";
        try
        {
            await _db.Insertable(new Logininfor
            {
                UserName = userName, Ipaddr = ip, LoginLocation = ClientInfo.GetLocation(ip),
                Browser = ClientInfo.GetBrowser(ua), Os = ClientInfo.GetOs(ua),
                Status = "1", Msg = msg, LoginTime = DateTime.UtcNow,
            }).ExecuteCommandAsync();
        }
        catch (Exception e) { Serilog.Log.ForContext<LoginService>().Warning(e, "写登录失败日志失败"); }
    }
}
