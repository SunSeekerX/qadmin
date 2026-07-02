using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// 角色分页查询：过滤 roleName/roleKey/status + 时间范围
public sealed class ReqRoleList : PageQuery
{
    public string? RoleName { get; set; }
    public string? RoleKey { get; set; }
    public string? Status { get; set; }
    public string? BeginTime { get; set; }
    public string? EndTime { get; set; }
}

// 新增角色：含 menuIds
public class ReqAddRole
{
    [Required] [MaxLength(30)] public string RoleName { get; set; } = "";
    [Required] public string RoleKey { get; set; } = "";
    public int RoleSort { get; set; }
    public string Status { get; set; } = "0";
    public bool MenuCheckStrictly { get; set; } = true;
    public bool DeptCheckStrictly { get; set; } = true;
    public string Remark { get; set; } = "";
    public List<int> MenuIds { get; set; } = new();
}

// 编辑角色：在新增基础上带 roleId
public sealed class ReqUpdateRole : ReqAddRole
{
    public int RoleId { get; set; }
}

// 分配数据权限：roleId + dataScope + deptCheckStrictly + deptIds
public sealed class ReqDataScope
{
    public int RoleId { get; set; }
    public string DataScope { get; set; } = "1";
    public bool DeptCheckStrictly { get; set; } = true;
    public List<int> DeptIds { get; set; } = new();
}

// 修改角色状态
public sealed class ReqRoleChangeStatus
{
    public int RoleId { get; set; }
    public string Status { get; set; } = "0";
}

// 角色下用户分页（allocatedList / unallocatedList 共用）
public sealed class ReqAllocatedList : PageQuery
{
    public int RoleId { get; set; }
    public string? UserName { get; set; }
    public string? Phonenumber { get; set; }
}

// 单个取消用户角色授权
public sealed class ReqCancelAuthUser
{
    public int RoleId { get; set; }
    public int UserId { get; set; }
}
