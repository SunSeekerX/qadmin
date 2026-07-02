using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

[ApiController]
[Route("system/dept")]
public sealed class DeptController : ControllerBase
{
    private readonly DeptService _svc;
    public DeptController(DeptService svc) => _svc = svc;

    // 新增部门
    [HttpPost("")]
    [RepeatSubmit]
    [RequiresPermissions("system:dept:add")]
    [Log("部门管理", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] SysDept dept)
    {
        dept.CreateBy = dept.UpdateBy = HttpContext.UserName();
        await _svc.AddOrUpdateAsync(dept, dept.ParentId);
        return null;
    }

    // 部门列表
    [HttpGet("list")]
    [RequiresPermissions("system:dept:query")]
    public async Task<object> List([FromQuery] string? deptName, [FromQuery] string? status)
        => new { data = await _svc.ListAsync(deptName, status) };

    // 获取部门树结构（带数据权限）；仅被用户新增/编辑表单调用，按 dept:query 或 user:add/edit 放行
    [HttpGet("treeselect")]
    [RequiresPermissions("system:dept:query", "system:user:add", "system:user:edit")]
    [DataScope]
    public async Task<object> Treeselect()
        => new { data = await _svc.TreeselectByOrgAsync(DataScopeContext.Get(HttpContext)) };

    // 通过 id 查询部门
    [HttpGet("{deptId}")]
    [RequiresPermissions("system:dept:query")]
    public async Task<object> One(int deptId)
        => new { data = await _svc.FindRawByIdAsync(deptId) };

    // 查询除自己(包括子类)外部门列表
    [HttpGet("list/exclude/{deptId}")]
    [RequiresPermissions("system:dept:query")]
    public async Task<object> OutList(int deptId)
        => new { data = await _svc.ListExcludeAsync(deptId) };

    // 修改部门
    [HttpPut("")]
    [RepeatSubmit]
    [RequiresPermissions("system:dept:edit")]
    [Log("部门管理", BusinessType.Update)]
    public async Task<object?> Update([FromBody] SysDept dept)
    {
        dept.UpdateBy = HttpContext.UserName();
        await _svc.AddOrUpdateAsync(dept, dept.ParentId);
        return null;
    }

    // 删除部门
    [HttpDelete("{deptId}")]
    [RequiresPermissions("system:dept:remove")]
    [Log("部门管理", BusinessType.Delete)]
    public async Task<object?> Delete(int deptId)
    {
        var childs = await _svc.FindChildsByParentIdAsync(deptId);
        if (childs.Count > 0) throw new ApiException("该部门下还存在其他部门，无法删除");
        await _svc.DeleteAsync(deptId, HttpContext.UserName());
        return null;
    }

    // 通过角色 Id 查询该角色的数据权限，返回 { depts, checkedKeys }；仅角色数据权限对话框调用，按 role:query 或 dept:query 放行
    [HttpGet("roleDeptTreeselect/{roleId}")]
    [RequiresPermissions("system:role:query", "system:dept:query")]
    public async Task<object> RoleDeptTreeselect(int roleId)
    {
        var depts = await _svc.TreeselectAsync();
        var checkedKeys = await _svc.GetCheckedKeysAsync(roleId);
        // 对齐 NestJS：{ depts, checkedKeys } 整体进 data（外层 { data = ... } 经 wrap 摊为 {code,msg,data:{...}}）
        return new { data = new { depts, checkedKeys } };
    }
}
