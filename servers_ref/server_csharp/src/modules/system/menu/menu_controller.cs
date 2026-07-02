using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

[ApiController]
[Route("system/menu")]
public sealed class MenuController : ControllerBase
{
    private readonly MenuService _svc;
    public MenuController(MenuService svc) => _svc = svc;

    [HttpGet("list")]
    [RequiresPermissions("system:menu:query")]
    public async Task<object> List([FromQuery] string? menuName, [FromQuery] string? status)
        => new { data = await _svc.ListAsync(menuName, status) };

    [HttpGet("list/exclude/{menuId}")]
    [RequiresPermissions("system:menu:query")]
    public async Task<object> ListExclude(int menuId) => new { data = await _svc.ListExcludeAsync(menuId) };

    [HttpGet("treeselect")]
    [RequiresPermissions("system:menu:query")]
    public async Task<object> Treeselect() => new { data = await _svc.TreeselectAsync() };

    [HttpGet("roleMenuTreeselect/{roleId}")]
    [RequiresPermissions("system:menu:query")]
    public async Task<object> RoleMenuTreeselect(int roleId) => new { data = await _svc.RoleMenuTreeselectAsync(roleId) };

    [HttpGet("{menuId}")]
    [RequiresPermissions("system:menu:query")]
    public async Task<object> One(int menuId) => new { data = await _svc.GetDetailAsync(menuId) };

    [HttpPost("")]
    [RequiresPermissions("system:menu:add")]
    [RepeatSubmit]
    [Log("菜单管理", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] SysMenu menu)
    {
        await _svc.CreateAsync(menu, HttpContext.UserName());
        return null;
    }

    [HttpPut("")]
    [RequiresPermissions("system:menu:edit")]
    [RepeatSubmit]
    [Log("菜单管理", BusinessType.Update)]
    public async Task<object?> Update([FromBody] SysMenu menu)
    {
        await _svc.UpdateAsync(menu, HttpContext.UserName());
        return null;
    }

    [HttpDelete("{menuId}")]
    [RequiresPermissions("system:menu:remove")]
    [Log("菜单管理", BusinessType.Delete)]
    public async Task<object?> Delete(int menuId)
    {
        await _svc.DeleteAsync(menuId);
        return null;
    }
}
