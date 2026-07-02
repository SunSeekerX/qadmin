using SqlSugar;

namespace QAdmin.Entities;

// 邮件模板，等价芋道 system_mail_template，程序关联 account_id（对齐 NestJS MailTemplate）
[SugarTable("mail_template")]
public class MailTemplate : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "code")]
    public string Code { get; set; } = "";

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    [SugarColumn(ColumnName = "nickname")]
    public string Nickname { get; set; } = "";

    [SugarColumn(ColumnName = "title")]
    public string Title { get; set; } = "";

    [SugarColumn(ColumnName = "content")]
    public string Content { get; set; } = "";

    [SugarColumn(ColumnName = "account_id")]
    public int AccountId { get; set; }

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";
}
