using SqlSugar;

namespace QAdmin.Entities;

// 租户套餐表，自身不隔离（对齐 NestJS TenantPackage）
// 套餐决定该租户的管理员能分配哪些菜单权限
[SugarTable("sys_tenant_package")]
public class SysTenantPackage : BaseEntity
{
    [SugarColumn(ColumnName = "package_id", IsPrimaryKey = true, IsIdentity = true)]
    public int PackageId { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    // 关联的菜单编号数组（JSON 列，SqlSugar 自动序列化 List<int> ↔ json）
    [SugarColumn(ColumnName = "menu_ids", IsJson = true)]
    public List<int> MenuIds { get; set; } = new();

    [SugarColumn(ColumnName = "del_flag")]
    public string DelFlag { get; set; } = "0";
}
