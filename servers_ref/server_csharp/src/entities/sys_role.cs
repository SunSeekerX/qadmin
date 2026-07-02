using SqlSugar;

namespace QAdmin.Entities;

[SugarTable("sys_role")]
public class SysRole : TenantBaseEntity
{
    [SugarColumn(ColumnName = "role_id", IsPrimaryKey = true, IsIdentity = true)]
    public int RoleId { get; set; }

    [SugarColumn(ColumnName = "role_name")]
    public string RoleName { get; set; } = "";

    [SugarColumn(ColumnName = "role_key")]
    public string RoleKey { get; set; } = "";

    [SugarColumn(ColumnName = "role_sort")]
    public int RoleSort { get; set; }

    [SugarColumn(ColumnName = "data_scope")]
    public string DataScope { get; set; } = "1";

    [SugarColumn(ColumnName = "menu_check_strictly")]
    public bool MenuCheckStrictly { get; set; } = true;

    [SugarColumn(ColumnName = "dept_check_strictly")]
    public bool DeptCheckStrictly { get; set; } = true;

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    [SugarColumn(ColumnName = "del_flag")]
    public string DelFlag { get; set; } = "0";

    // 用户授权角色列表中标记是否已分配（非 DB 列）
    [SugarColumn(IsIgnore = true)]
    public bool? Flag { get; set; }
}
