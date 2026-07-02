using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// ========== 渠道 ==========

// 新增渠道（对齐 NestJS ReqAddSmsChannelDto = OmitType(SmsChannel, ['id'])）
public class ReqAddSmsChannel
{
    public string Signature { get; set; } = "";
    [Required] public string Code { get; set; } = "";
    public string ApiUrl { get; set; } = "";
    public string ApiKey { get; set; } = "";
    public string ApiSecret { get; set; } = "";
    public string Status { get; set; } = "0";
}

// 编辑渠道（带主键）
public sealed class ReqUpdateSmsChannel : ReqAddSmsChannel
{
    public int Id { get; set; }
}

// 分页查询渠道（signature 模糊，status 精确）
public sealed class ReqSmsChannelList : PageQuery
{
    public string? Signature { get; set; }
    public string? Status { get; set; }
}

// ========== 模板 ==========

// 新增模板（对齐 NestJS ReqAddSmsTemplateDto = OmitType(SmsTemplate, ['id'])）
public class ReqAddSmsTemplate
{
    [Required] public string Code { get; set; } = "";
    public string Name { get; set; } = "";
    [Required] public string Content { get; set; } = "";
    public string ApiTemplateId { get; set; } = "";
    public int ChannelId { get; set; }
    public string Status { get; set; } = "0";
}

// 编辑模板（带主键）
public sealed class ReqUpdateSmsTemplate : ReqAddSmsTemplate
{
    public int Id { get; set; }
}

// 分页查询模板（code 模糊，status 精确）
public sealed class ReqSmsTemplateList : PageQuery
{
    public string? Code { get; set; }
    public string? Status { get; set; }
}

// ========== 日志 / 发送 ==========

// 分页查询发送日志（mobile 模糊，sendStatus 精确）
public sealed class ReqSmsLogList : PageQuery
{
    public string? Mobile { get; set; }
    public string? SendStatus { get; set; }
}

// 发送测试短信
public sealed class ReqSendSms
{
    public string Mobile { get; set; } = "";
    public string TemplateCode { get; set; } = "";
    public Dictionary<string, object>? Params { get; set; }
}
