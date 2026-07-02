using SqlSugar;

namespace QAdmin.Entities;

// 邮件发送日志（日志表，只有 create_time，按约定不继承 BaseEntity，对齐 NestJS MailLog）
[SugarTable("mail_log")]
public class MailLog
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "account_id")]
    public int AccountId { get; set; }

    [SugarColumn(ColumnName = "template_id")]
    public int TemplateId { get; set; }

    [SugarColumn(ColumnName = "template_code")]
    public string TemplateCode { get; set; } = "";

    [SugarColumn(ColumnName = "to_mail")]
    public string ToMail { get; set; } = "";

    [SugarColumn(ColumnName = "title")]
    public string Title { get; set; } = "";

    [SugarColumn(ColumnName = "content", IsNullable = true)]
    public string? Content { get; set; }

    // 发送状态（0待发 1成功 2失败）
    [SugarColumn(ColumnName = "send_status")]
    public string SendStatus { get; set; } = "0";

    [SugarColumn(ColumnName = "error_msg")]
    public string ErrorMsg { get; set; } = "";

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }
}
