using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using StackExchange.Redis;
using ClientInfo = QAdmin.Common.ClientInfo;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

// 租户管理（对齐 NestJS TenantController）。
// NestJS 类级 @UseGuards(PlatformAdminGuard)：非公开接口要求 tenantId==0（平台超管），公开接口放行。
[ApiController]
[Route("system/tenant")]
public sealed class TenantController : ControllerBase
{
    private readonly TenantService _tenantService;
    private readonly IConnectionMultiplexer _mux;
    public TenantController(TenantService tenantService, IConnectionMultiplexer mux)
    {
        _tenantService = tenantService;
        _mux = mux;
    }

    // 平台超管校验：仅系统租户（tenantId=0）可操作（对齐 PlatformAdminGuard）
    private void RequirePlatformAdmin()
    {
        if (HttpContext.TenantId() != 0) throw new ApiException("仅平台超级管理员可操作", 403);
    }

    // 启用租户列表，登录前下拉用，公开
    [HttpGet("simple-list")]
    [AllowAnonymous]
    public async Task<object> SimpleList() => new { data = await _tenantService.GetSimpleListAsync() };

    // 按域名取启用租户编号，登录页自动定位，公开
    [HttpGet("get-id-by-website")]
    [AllowAnonymous]
    public async Task<object> GetIdByWebsite([FromQuery] string? website) =>
        new { data = await _tenantService.GetTenantIdByWebsiteAsync(website) };

    // 按租户名取启用租户编号，公开
    [HttpGet("get-id-by-name")]
    [AllowAnonymous]
    public async Task<object> GetIdByName([FromQuery] string? name) =>
        new { data = await _tenantService.GetTenantIdByNameAsync(name) };

    // 租户自助注册，公开（图形验证码 + 严格限流防滥用，限流需在 Program 接线，见说明）
    [HttpPost("register")]
    [AllowAnonymous]
    public async Task<object?> Register([FromBody] ReqRegisterTenant dto)
    {
        // 路由级严格限流 5 次/分钟（对齐 NestJS @Throttle({limit:5,ttl:60000})），缩小自助注册暴露面
        var db = _mux.GetDatabase();
        var key = $"qadmin:throttle:tenant_register:{ClientInfo.GetIp(HttpContext)}";
        var n = await db.StringIncrementAsync(key);
        if (n == 1) await db.KeyExpireAsync(key, TimeSpan.FromSeconds(60));
        if (n > 5) throw new ApiException("操作过于频繁，请稍后再试");

        await _tenantService.RegisterTenantAsync(dto);
        return null;
    }

    [HttpGet("list")]
    [RequiresPermissions("system:tenant:query")]
    public async Task<object> List([FromQuery] ReqTenantList dto)
    {
        RequirePlatformAdmin();
        return await _tenantService.ListAsync(dto);
    }

    [HttpGet("{id}")]
    [RequiresPermissions("system:tenant:query")]
    public async Task<object> Get(int id)
    {
        RequirePlatformAdmin();
        return new { data = await _tenantService.FindByIdAsync(id) };
    }

    [HttpPost("")]
    [RequiresPermissions("system:tenant:add")]
    [Log("租户管理", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] ReqAddTenant dto)
    {
        RequirePlatformAdmin();
        await _tenantService.CreateTenantAsync(dto, HttpContext.UserName());
        return null;
    }

    [HttpPut("")]
    [RequiresPermissions("system:tenant:edit")]
    [Log("租户管理", BusinessType.Update)]
    public async Task<object?> Update([FromBody] ReqUpdateTenant dto)
    {
        RequirePlatformAdmin();
        await _tenantService.UpdateTenantAsync(dto, HttpContext.UserName());
        return null;
    }

    [HttpDelete("{ids}")]
    [RequiresPermissions("system:tenant:remove")]
    [Log("租户管理", BusinessType.Delete)]
    public async Task<object?> Delete(string ids)
    {
        RequirePlatformAdmin();
        var idList = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _tenantService.DeleteTenantAsync(idList, HttpContext.UserName());
        return null;
    }
}
