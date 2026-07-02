using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// ========== 账号 ==========

// 新增账号（对齐 NestJS ReqAddMailAccountDto = OmitType(MailAccount, ['id'])）
public class ReqAddMailAccount
{
    public string Name { get; set; } = "";
    [Required] public string Mail { get; set; } = "";
    public string Username { get; set; } = "";
    public string Password { get; set; } = "";
    [Required] public string Host { get; set; } = "";
    public int Port { get; set; } = 465;
    public string Ssl { get; set; } = "1";
    public string Status { get; set; } = "0";
}

// 编辑账号（带主键）
public sealed class ReqUpdateMailAccount : ReqAddMailAccount
{
    public int Id { get; set; }
}

// 分页查询账号（mail 模糊，status 精确）
public sealed class ReqMailAccountList : PageQuery
{
    public string? Mail { get; set; }
    public string? Status { get; set; }
}

// ========== 模板 ==========

// 新增模板（对齐 NestJS ReqAddMailTemplateDto = OmitType(MailTemplate, ['id'])）
public class ReqAddMailTemplate
{
    [Required] public string Code { get; set; } = "";
    public string Name { get; set; } = "";
    public string Nickname { get; set; } = "";
    [Required] public string Title { get; set; } = "";
    [Required] public string Content { get; set; } = "";
    public int AccountId { get; set; }
    public string Status { get; set; } = "0";
}

// 编辑模板（带主键）
public sealed class ReqUpdateMailTemplate : ReqAddMailTemplate
{
    public int Id { get; set; }
}

// 分页查询模板（code 模糊，status 精确）
public sealed class ReqMailTemplateList : PageQuery
{
    public string? Code { get; set; }
    public string? Status { get; set; }
}

// ========== 日志 / 发送 ==========

// 分页查询发送日志（toMail 模糊，sendStatus 精确）
public sealed class ReqMailLogList : PageQuery
{
    public string? ToMail { get; set; }
    public string? SendStatus { get; set; }
}

// 发送测试邮件
public sealed class ReqSendMail
{
    public string To { get; set; } = "";
    public string TemplateCode { get; set; } = "";
    public Dictionary<string, object>? Params { get; set; }
}
