using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

// 租户套餐管理（对齐 NestJS TenantPackageController）。
// NestJS 类级 @UseGuards(PlatformAdminGuard)：所有接口要求 tenantId==0（平台超管）。
[ApiController]
[Route("system/tenant-package")]
public sealed class TenantPackageController : ControllerBase
{
    private readonly TenantPackageService _packageService;
    private readonly TenantService _tenantService;

    public TenantPackageController(TenantPackageService packageService, TenantService tenantService)
    {
        _packageService = packageService;
        _tenantService = tenantService;
    }

    // 平台超管校验：仅系统租户（tenantId=0）可操作（对齐 PlatformAdminGuard）
    private void RequirePlatformAdmin()
    {
        if (HttpContext.TenantId() != 0) throw new ApiException("仅平台超级管理员可操作", 403);
    }

    // 启用套餐列表，新增/编辑租户时下拉用（无权限码，但需平台超管登录态）
    [HttpGet("enabled-list")]
    public async Task<object> EnabledList()
    {
        RequirePlatformAdmin();
        return new { data = await _packageService.ListEnabledAsync() };
    }

    [HttpGet("list")]
    [RequiresPermissions("system:tenant:query")]
    public async Task<object> List([FromQuery] ReqPackageList dto)
    {
        RequirePlatformAdmin();
        return await _packageService.ListAsync(dto);
    }

    [HttpGet("{id}")]
    [RequiresPermissions("system:tenant:query")]
    public async Task<object> Get(int id)
    {
        RequirePlatformAdmin();
        return new { data = await _packageService.FindByIdAsync(id) };
    }

    [HttpPost("")]
    [RequiresPermissions("system:tenant:add")]
    [Log("租户套餐", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] ReqAddPackage dto)
    {
        RequirePlatformAdmin();
        await _packageService.AddPackageAsync(dto);
        return null;
    }

    [HttpPut("")]
    [RequiresPermissions("system:tenant:edit")]
    [Log("租户套餐", BusinessType.Update)]
    public async Task<object?> Update([FromBody] ReqUpdatePackage dto)
    {
        RequirePlatformAdmin();
        // 菜单变化时级联更新该套餐下所有租户的角色权限（对齐 NestJS 回调注入，避免双向依赖）
        await _packageService.UpdatePackageAsync(dto,
            (packageId, menuIds) => _tenantService.OnPackageMenuChangeAsync(packageId, menuIds));
        return null;
    }

    [HttpDelete("{ids}")]
    [RequiresPermissions("system:tenant:remove")]
    [Log("租户套餐", BusinessType.Delete)]
    public async Task<object?> Delete(string ids)
    {
        RequirePlatformAdmin();
        var idList = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _packageService.DeleteAsync(idList, HttpContext.UserName(),
            packageId => _tenantService.CountByPackageIdAsync(packageId));
        return null;
    }
}
