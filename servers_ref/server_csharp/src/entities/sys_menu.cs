using SqlSugar;
using System.ComponentModel.DataAnnotations;

namespace QAdmin.Entities;

[SugarTable("sys_menu")]
public class SysMenu : BaseEntity
{
    [SugarColumn(ColumnName = "menu_id", IsPrimaryKey = true, IsIdentity = true)]
    public int MenuId { get; set; }

    [Required]
    [SugarColumn(ColumnName = "menu_name")]
    public string MenuName { get; set; } = "";

    // FK 自引用列（snake_case）；JSON 字段名为 parentId
    [SugarColumn(ColumnName = "parent_menu_id", IsNullable = true)]
    public int? ParentId { get; set; }

    [SugarColumn(ColumnName = "order_num")]
    public int OrderNum { get; set; }

    // DB 为 NOT NULL DEFAULT ''（对齐 NestJS default:''）；客户端省略时须落 '' 而非 NULL
    [SugarColumn(ColumnName = "path")]
    public string Path { get; set; } = "";

    [SugarColumn(ColumnName = "component", IsNullable = true)]
    public string? Component { get; set; }

    [SugarColumn(ColumnName = "query", IsNullable = true)]
    public string? Query { get; set; }

    [SugarColumn(ColumnName = "is_frame")]
    public int IsFrame { get; set; } = 1;

    [Required]
    [SugarColumn(ColumnName = "menu_type")]
    public string MenuType { get; set; } = "";

    [SugarColumn(ColumnName = "visible")]
    public string Visible { get; set; } = "0";

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    [SugarColumn(ColumnName = "perms", IsNullable = true)]
    public string? Perms { get; set; }

    [SugarColumn(ColumnName = "icon")]
    public string Icon { get; set; } = "#";

    // DB 为 NOT NULL DEFAULT ''；由 CreateAsync 计算物化路径后回填，客户端不传须落 ''
    [SugarColumn(ColumnName = "mpath")]
    public string Mpath { get; set; } = "";

    [SugarColumn(ColumnName = "is_cache")]
    public string IsCache { get; set; } = "0";
}
