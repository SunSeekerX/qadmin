using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Tenant;
using QAdmin.Middleware;
using QAdmin.Modules.Login;

namespace QAdmin.Modules.System;

// 社交登录（对齐 NestJS SocialController，路由 system/social）
[ApiController]
[Route("system/social")]
public sealed class SocialController : ControllerBase
{
    private readonly SocialService _svc;
    private readonly LoginService _login;
    private readonly UserService _userService;
    private readonly TenantService _tenantSvc;

    public SocialController(SocialService svc, LoginService login, UserService userService, TenantService tenantSvc)
    {
        _svc = svc; _login = login; _userService = userService; _tenantSvc = tenantSvc;
    }

    // 获取授权跳转地址
    [HttpGet("authorize-url")]
    [AllowAnonymous]
    public async Task<object> AuthorizeUrl([FromQuery] string type, [FromQuery] string redirectUri, [FromQuery] string state)
        => new { data = await _svc.BuildAuthorizeUrlAsync(type, redirectUri, state) };

    // 社交登录（未绑定返回 bound:false，前端引导账号密码绑定）
    [HttpPost("login")]
    [AllowAnonymous]
    public async Task<object> Login([FromBody] ReqSocialLogin req)
    {
        var userId = await _svc.ResolveLoginUserAsync(req.Type, req.Code, req.RedirectUri);
        if (userId == null) return new { data = new { bound = false } };
        // [人工决策-2026-06-29 14:45:33] 社交登录对齐 NestJS issueTokenForSocial：忽略租户过滤全局查 user → 复核 del/status → validTenant → 在真实租户上下文签发
        SysUser? user = null;
        await TenantContext.RunIgnoreAsync(async () => user = await _userService.FindByIdAsync(userId.Value));
        if (user == null) throw BizErrors.BizError("USER_NOT_EXIST");
        if (user.Status != "0") throw BizErrors.BizError("USER_DISABLED");
        if (TenantContext.Enabled) await _tenantSvc.ValidTenantAsync(user.TenantId);
        object result = null!;
        await TenantContext.RunWithTenantAsync(user.TenantId, async () => result = await _login.IssueTokenAsync(HttpContext, user));
        return result;
    }

    // 绑定第三方账号到当前用户
    [HttpPost("bind")]
    [Log("社交账号绑定", BusinessType.Grant)]
    public async Task<object?> Bind([FromBody] ReqSocialBind req)
    {
        await _svc.BindAsync((int)HttpContext.UserId(), req.Type, req.Code, req.RedirectUri);
        return null;
    }

    // 解绑第三方账号
    [HttpDelete("unbind/{type}")]
    public async Task<object?> Unbind(string type)
    {
        await _svc.UnbindAsync((int)HttpContext.UserId(), type);
        return null;
    }

    // 我的社交绑定列表
    [HttpGet("my-binds")]
    public async Task<object> MyBinds() => new { data = await _svc.MyBindsAsync((int)HttpContext.UserId()) };

    // ========== 客户端配置 ==========

    [HttpGet("client/list")]
    [RequiresPermissions("system:social-client:query")]
    public async Task<object> ClientList([FromQuery] ReqSocialClientList req) => await _svc.ClientListAsync(req);

    [HttpGet("client/{id}")]
    [RequiresPermissions("system:social-client:query")]
    public async Task<object> ClientDetail(int id) => new { data = await _svc.FindClientByIdAsync(id) };

    [HttpPost("client")]
    [RequiresPermissions("system:social-client:add")]
    [Log("社交客户端", BusinessType.Insert)]
    public async Task<object?> AddClient([FromBody] ReqAddSocialClient req) { await _svc.AddClientAsync(req); return null; }

    [HttpPut("client")]
    [RequiresPermissions("system:social-client:edit")]
    [Log("社交客户端", BusinessType.Update)]
    public async Task<object?> UpdateClient([FromBody] ReqUpdateSocialClient req) { await _svc.UpdateClientAsync(req); return null; }

    [HttpDelete("client/{ids}")]
    [RequiresPermissions("system:social-client:remove")]
    public async Task<object?> DeleteClient(string ids)
    {
        var idArr = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToArray();
        await _svc.DeleteClientAsync(idArr);
        return null;
    }
}
