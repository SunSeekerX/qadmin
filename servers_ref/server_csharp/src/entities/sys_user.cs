using System.Text.Json.Serialization;
using SqlSugar;

namespace QAdmin.Entities;

// 对应共享库表 sys_user
[SugarTable("sys_user")]
public class SysUser : TenantBaseEntity
{
    [SugarColumn(ColumnName = "user_id", IsPrimaryKey = true, IsIdentity = true)]
    public int UserId { get; set; }

    // FK 列（snake_case）：dept_dept_id
    [SugarColumn(ColumnName = "dept_dept_id", IsNullable = true)]
    public int? DeptId { get; set; }

    [SugarColumn(ColumnName = "user_name")]
    public string UserName { get; set; } = "";

    [SugarColumn(ColumnName = "nick_name")]
    public string NickName { get; set; } = "";

    [SugarColumn(ColumnName = "user_type")]
    public string UserType { get; set; } = "00";

    [SugarColumn(ColumnName = "email", IsNullable = true)]
    public string? Email { get; set; }

    [SugarColumn(ColumnName = "phonenumber", IsNullable = true)]
    public string? Phonenumber { get; set; }

    [SugarColumn(ColumnName = "sex")]
    public string Sex { get; set; } = "0";

    [SugarColumn(ColumnName = "avatar")]
    public string Avatar { get; set; } = "";

    [JsonIgnore]
    [SugarColumn(ColumnName = "password")]
    public string Password { get; set; } = "";

    [JsonIgnore]
    [SugarColumn(ColumnName = "salt")]
    public string Salt { get; set; } = "";

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    [SugarColumn(ColumnName = "del_flag")]
    public string DelFlag { get; set; } = "0";

    [SugarColumn(ColumnName = "login_ip")]
    public string LoginIp { get; set; } = "";

    [SugarColumn(ColumnName = "login_date", IsNullable = true)]
    public DateTime? LoginDate { get; set; }

    [SugarColumn(ColumnName = "allow_multi_session")]
    public int AllowMultiSession { get; set; }

    // 以下非 DB 列，仅 getInfo/detail 序列化用（程序填充）
    [SugarColumn(IsIgnore = true)]
    public object? Dept { get; set; }

    [SugarColumn(IsIgnore = true)]
    public List<SysPost>? Posts { get; set; }

    [SugarColumn(IsIgnore = true)]
    public List<SysRole>? Roles { get; set; }
}
