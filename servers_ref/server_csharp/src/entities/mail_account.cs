using System.Text.Json.Serialization;
using SqlSugar;

namespace QAdmin.Entities;

// 邮箱账号，等价芋道 system_mail_account（SMTP 发件账号，对齐 NestJS MailAccount）
[SugarTable("mail_account")]
public class MailAccount : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    [SugarColumn(ColumnName = "mail")]
    public string Mail { get; set; } = "";

    [SugarColumn(ColumnName = "username")]
    public string Username { get; set; } = "";

    // SMTP 密码（凭据，出参不序列化，对齐 NestJS @Sensitive）
    [JsonIgnore]
    [SugarColumn(ColumnName = "password")]
    public string Password { get; set; } = "";

    [SugarColumn(ColumnName = "host")]
    public string Host { get; set; } = "";

    [SugarColumn(ColumnName = "port")]
    public int Port { get; set; } = 465;

    [SugarColumn(ColumnName = "ssl")]
    public string Ssl { get; set; } = "1";

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";
}
