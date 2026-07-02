using SqlSugar;

namespace QAdmin.Entities;

// 站内信模板，等价芋道 system_notify_template（对齐 NestJS NotifyTemplate）
[SugarTable("notify_template")]
public class NotifyTemplate : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    [SugarColumn(ColumnName = "code")]
    public string Code { get; set; } = "";

    [SugarColumn(ColumnName = "nickname")]
    public string Nickname { get; set; } = "";

    [SugarColumn(ColumnName = "content")]
    public string Content { get; set; } = "";

    [SugarColumn(ColumnName = "type")]
    public string Type { get; set; } = "system";

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";
}
