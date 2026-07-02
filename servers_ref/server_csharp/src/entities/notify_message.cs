using SqlSugar;

namespace QAdmin.Entities;

// 站内信消息，等价芋道 system_notify_message（按 userId 归属，程序关联，对齐 NestJS NotifyMessage）
[SugarTable("notify_message")]
public class NotifyMessage : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "user_id")]
    public int UserId { get; set; }

    [SugarColumn(ColumnName = "template_id")]
    public int TemplateId { get; set; }

    [SugarColumn(ColumnName = "template_code")]
    public string TemplateCode { get; set; } = "";

    [SugarColumn(ColumnName = "template_nickname")]
    public string TemplateNickname { get; set; } = "";

    [SugarColumn(ColumnName = "template_content")]
    public string TemplateContent { get; set; } = "";

    [SugarColumn(ColumnName = "template_type")]
    public string TemplateType { get; set; } = "system";

    [SugarColumn(ColumnName = "read_status")]
    public string ReadStatus { get; set; } = "0";

    [SugarColumn(ColumnName = "read_time", IsNullable = true)]
    public DateTime? ReadTime { get; set; }
}
