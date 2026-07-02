using Microsoft.AspNetCore.Mvc;
using MiniExcelLibs;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

[ApiController]
[Route("system/role")]
public sealed class RoleController : ControllerBase
{
    private readonly RoleService _svc;
    public RoleController(RoleService svc) => _svc = svc;

    // 新增角色
    [HttpPost("")]
    [RepeatSubmit]
    [RequiresPermissions("system:role:add")]
    [Log("角色管理", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] ReqAddRole req)
    {
        // roleKey 空串绕过唯一去重（去重被"仅非空才查"短路），入口挡掉（对齐 NestJS role 实体 @IsNotEmpty）
        if (string.IsNullOrEmpty(req.RoleKey)) throw BizErrors.ValidationError("isNotEmpty", "roleKey");
        await _svc.AddAsync(req, HttpContext.UserName());
        return null;
    }

    // 分页查询角色列表
    [HttpGet("list")]
    [RequiresPermissions("system:role:query")]
    public async Task<object> List([FromQuery] ReqRoleList req) => await _svc.ListAsync(req);

    // 通过 Id 查询角色
    [HttpGet("{roleId}")]
    [RequiresPermissions("system:role:query")]
    public async Task<object> One(int roleId) => new { data = await _svc.GetByIdAsync(roleId) };

    // 编辑角色
    [HttpPut("")]
    [RepeatSubmit]
    [RequiresPermissions("system:role:edit")]
    [Log("角色管理", BusinessType.Update)]
    public async Task<object?> Update([FromBody] ReqUpdateRole req)
    {
        // roleId 缺失/<=0 会掉进 service 的新增分支误创建角色，入口挡掉（对齐 NestJS 更新 DTO @Min(1)）
        if (req.RoleId < 1) throw BizErrors.ValidationError("min", "roleId");
        // roleKey 空串绕过唯一去重，入口挡掉（对齐 NestJS role 实体 @IsNotEmpty）
        if (string.IsNullOrEmpty(req.RoleKey)) throw BizErrors.ValidationError("isNotEmpty", "roleKey");
        await _svc.UpdateAsync(req, HttpContext.UserName());
        return null;
    }

    // 分配数据权限
    [HttpPut("dataScope")]
    [RequiresPermissions("system:role:edit")]
    [RepeatSubmit]
    public async Task<object?> DataScope([FromBody] ReqDataScope req)
    {
        await _svc.UpdateDataScopeAsync(req, HttpContext.UserName());
        return null;
    }

    // 删除角色
    [HttpDelete("{roleIds}")]
    [RequiresPermissions("system:role:remove")]
    [Log("角色管理", BusinessType.Delete)]
    public async Task<object?> Delete(string roleIds)
    {
        var ids = roleIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteAsync(ids, HttpContext.UserName());
        return null;
    }

    // 更改角色状态
    [HttpPut("changeStatus")]
    [RequiresPermissions("system:role:edit")]
    [RepeatSubmit]
    public async Task<object?> ChangeStatus([FromBody] ReqRoleChangeStatus req)
    {
        await _svc.ChangeStatusAsync(req.RoleId, req.Status, HttpContext.UserName());
        return null;
    }

    // 导出角色列表
    [HttpPost("export")]
    [RequiresPermissions("system:role:export")]
    [RepeatSubmit]
    [Keep]
    [Log("角色管理", BusinessType.Export, SaveResponse = false)]
    public async Task<object?> Export([FromBody] ReqRoleList req)
    {
        var rows = await _svc.ListForExportAsync(req);
        // 导出列对齐实体 @Excel 字段：roleId / roleName / roleKey / roleSort / status
        var data = rows.Select(r => new Dictionary<string, object>
        {
            ["角色ID"] = r.RoleId,
            ["角色名称"] = r.RoleName,
            ["角色权限字符串"] = r.RoleKey,
            ["显示顺序"] = r.RoleSort,
            ["角色状态"] = r.Status,
        }).ToList();
        using var ms = new MemoryStream();
        await ms.SaveAsAsync(data);
        return File(ms.ToArray(), "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "role.xlsx");
    }

    // 分页获取角色下的用户列表
    [HttpGet("authUser/allocatedList")]
    [RequiresPermissions("system:role:query")]
    public async Task<object> AllocatedList([FromQuery] ReqAllocatedList req)
        => await _svc.AllocatedListByRoleIdAsync(req, reverse: false);

    // 单个取消用户角色授权
    [HttpPut("authUser/cancel")]
    [RequiresPermissions("system:role:edit")]
    [RepeatSubmit]
    public async Task<object?> Cancel([FromBody] ReqCancelAuthUser req)
    {
        await _svc.CancelAsync(req.RoleId, new List<int> { req.UserId });
        return null;
    }

    // 批量取消用户角色授权
    [HttpPut("authUser/cancelAll")]
    [RequiresPermissions("system:role:edit")]
    [RepeatSubmit]
    public async Task<object?> CancelAll([FromQuery] int roleId, [FromQuery] string userIds)
    {
        var ids = userIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.CancelAsync(roleId, ids);
        return null;
    }

    // 分页获取该角色下不存在的用户列表
    [HttpGet("authUser/unallocatedList")]
    [RequiresPermissions("system:role:query")]
    public async Task<object> UnallocatedList([FromQuery] ReqAllocatedList req)
        => await _svc.AllocatedListByRoleIdAsync(req, reverse: true);

    // 给角色分配用户
    [HttpPut("authUser/selectAll")]
    [RequiresPermissions("system:role:edit")]
    [RepeatSubmit]
    public async Task<object?> SelectAll([FromQuery] int roleId, [FromQuery] string userIds)
    {
        var ids = userIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.SelectAllAsync(roleId, ids);
        return null;
    }
}
