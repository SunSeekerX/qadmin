using SqlSugar;

namespace QAdmin.Modules.Biz;

// 导航分类。权威：NestJS nav.entities.ts，表 biz_nav_category。
// 无 version 列，故不继承 BaseEntity，公共审计列在此显式声明（对齐 isay）。
[SugarTable("biz_nav_category")]
public sealed class BizNavCategory
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    [SugarColumn(ColumnName = "sort")]
    public int Sort { get; set; }

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }

    [SugarColumn(ColumnName = "update_time")]
    public DateTime UpdateTime { get; set; }

    [SugarColumn(ColumnName = "create_by")]
    public string CreateBy { get; set; } = "";

    [SugarColumn(ColumnName = "update_by")]
    public string UpdateBy { get; set; } = "";

    [SugarColumn(ColumnName = "remark")]
    public string Remark { get; set; } = "";
}

// 导航网站。权威：NestJS nav.entities.ts，表 biz_nav_website。
// categoryId 列名为驼峰（DB 原样），程序关联无外键。color 可空。
[SugarTable("biz_nav_website")]
public sealed class BizNavWebsite
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    [SugarColumn(ColumnName = "description")]
    public string Description { get; set; } = "";

    [SugarColumn(ColumnName = "url")]
    public string Url { get; set; } = "";

    [SugarColumn(ColumnName = "color", IsNullable = true)]
    public string? Color { get; set; }

    [SugarColumn(ColumnName = "sort")]
    public int Sort { get; set; }

    [SugarColumn(ColumnName = "categoryId")]
    public int CategoryId { get; set; }

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }

    [SugarColumn(ColumnName = "update_time")]
    public DateTime UpdateTime { get; set; }

    [SugarColumn(ColumnName = "create_by")]
    public string CreateBy { get; set; } = "";

    [SugarColumn(ColumnName = "update_by")]
    public string UpdateBy { get; set; } = "";

    [SugarColumn(ColumnName = "remark")]
    public string Remark { get; set; } = "";
}
