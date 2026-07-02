using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// 新增模板（对齐 NestJS ReqAddNotifyTemplateDto = OmitType(NotifyTemplate, ['id'])）
public class ReqAddNotifyTemplate
{
    [Required] public string Name { get; set; } = "";
    [Required] public string Code { get; set; } = "";
    public string Nickname { get; set; } = "";
    [Required] public string Content { get; set; } = "";
    public string Type { get; set; } = "system";
    public string Status { get; set; } = "0";
}

// 编辑模板（带主键）
public sealed class ReqUpdateNotifyTemplate : ReqAddNotifyTemplate
{
    public int Id { get; set; }
}

// 分页查询模板（name/code 模糊，status 精确）
public sealed class ReqNotifyTemplateList : PageQuery
{
    public string? Name { get; set; }
    public string? Code { get; set; }
    public string? Status { get; set; }
}

// 我的消息分页（readStatus 精确）
public sealed class ReqMyMessageList : PageQuery
{
    public string? ReadStatus { get; set; }
}

// 标记已读
public sealed class ReqRead
{
    public int[] Ids { get; set; } = Array.Empty<int>();
}

// 按模板发送站内信（测试/手动）
public sealed class ReqSendNotify
{
    public string TemplateCode { get; set; } = "";
    public int UserId { get; set; }
    public Dictionary<string, object>? Params { get; set; }
}
