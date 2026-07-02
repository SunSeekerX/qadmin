using SqlSugar;
using System.ComponentModel.DataAnnotations;

namespace QAdmin.Entities;

[SugarTable("sys_dept")]
public class SysDept : TenantBaseEntity
{
    [SugarColumn(ColumnName = "dept_id", IsPrimaryKey = true, IsIdentity = true)]
    public int DeptId { get; set; }

    [SugarColumn(ColumnName = "parent_dept_id", IsNullable = true)]
    public int? ParentDeptId { get; set; }

    // DB 为 NOT NULL DEFAULT ''；由 AddOrUpdateAsync 计算物化路径后回填，客户端不传须落 ''
    [SugarColumn(ColumnName = "mpath")]
    public string Mpath { get; set; } = "";

    [Required]
    [SugarColumn(ColumnName = "dept_name")]
    public string DeptName { get; set; } = "";

    [SugarColumn(ColumnName = "order_num")]
    public int OrderNum { get; set; }

    [SugarColumn(ColumnName = "leader", IsNullable = true)]
    public string? Leader { get; set; }

    [SugarColumn(ColumnName = "phone", IsNullable = true)]
    public string? Phone { get; set; }

    [SugarColumn(ColumnName = "email", IsNullable = true)]
    public string? Email { get; set; }

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    [SugarColumn(ColumnName = "del_flag")]
    public string DelFlag { get; set; } = "0";

    // 前端契约字段 parentId（非 DB 列，从 parent_dept_id 填充）
    [SugarColumn(IsIgnore = true)]
    public int ParentId { get; set; }
}
