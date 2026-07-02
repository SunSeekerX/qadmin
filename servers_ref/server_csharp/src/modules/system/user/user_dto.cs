using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

public sealed class ReqUserList : PageQuery
{
    public string? UserName { get; set; }
    public string? Phonenumber { get; set; }
    public string? Status { get; set; }
    public int? DeptId { get; set; }
    public string? BeginTime { get; set; }
    public string? EndTime { get; set; }
}

public class ReqAddUser
{
    [Required] public string UserName { get; set; } = "";
    [Required] public string NickName { get; set; } = "";
    [Required] public string Password { get; set; } = "";
    public int? DeptId { get; set; }
    public string? Email { get; set; }
    public string? Phonenumber { get; set; }
    public string Sex { get; set; } = "0";
    public string Status { get; set; } = "0";
    public string Remark { get; set; } = "";
    public List<int> PostIds { get; set; } = new();
    public List<int> RoleIds { get; set; } = new();
}

public sealed class ReqUpdateUser : ReqAddUser
{
    public int UserId { get; set; }
    // 对齐 NestJS ReqUpdateSysUserDto = OmitType(SysUser,['password'])：编辑不改密码，覆盖去掉父类 [Required]
    public new string? Password { get; set; }
}

public sealed class ReqResetPwd
{
    public int UserId { get; set; }
    public string Password { get; set; } = "";
}

public sealed class ReqChangeStatus
{
    public int UserId { get; set; }
    public string Status { get; set; } = "0";
}

public sealed class ReqUpdateSelfPwd
{
    public string OldPassword { get; set; } = "";
    public string NewPassword { get; set; } = "";
}

public sealed class ReqUpdatePaginationPref
{
    // 对齐 NestJS：key 必填 + MaxLength(100)，size 1-1000
    [Required] [MaxLength(100)] public string Key { get; set; } = "";
    [Range(1, 1000)] public int Size { get; set; }
}

// Excel 导入行
public sealed class ImportUserRow
{
    public string? UserName { get; set; }
    public string? NickName { get; set; }
    public string? Email { get; set; }
    public string? Phonenumber { get; set; }
    public string? Sex { get; set; }
    public string? Password { get; set; }
    public string? Status { get; set; }
    public string? DeptId { get; set; }
    public string? RoleIds { get; set; }
    public string? PostIds { get; set; }
}

// 列表行（含 JOIN 出来的部门名）
public sealed class UserListRow
{
    public int UserId { get; set; }
    public int? DeptId { get; set; }
    public string UserName { get; set; } = "";
    public string NickName { get; set; } = "";
    public string? Email { get; set; }
    public string? Phonenumber { get; set; }
    public string Sex { get; set; } = "0";
    public string Status { get; set; } = "0";
    public DateTime CreateTime { get; set; }
    public string Remark { get; set; } = "";
    public string? DeptName { get; set; }
}
