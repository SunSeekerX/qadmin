using SqlSugar;

namespace QAdmin.Modules.Biz;

// 随言（微语）。权威：NestJS isay.entities.ts，表 biz_isay。
// 无 version/tenant 列，故不继承 BaseEntity，公共审计列在此显式声明。
[SugarTable("biz_isay")]
public sealed class BizIsay
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "content")]
    public string Content { get; set; } = "";

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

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
