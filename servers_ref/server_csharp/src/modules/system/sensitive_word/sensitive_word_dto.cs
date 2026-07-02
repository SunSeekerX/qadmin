using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// 分页查询敏感词（word 模糊、status 精确，均可选）
public sealed class ReqSensitiveWordList : PageQuery
{
    public string? Word { get; set; }
    public string? Status { get; set; }
}

// 新增敏感词（对齐 NestJS OmitType(SensitiveWord,['id'])，实际仅 word/status 入库）
public sealed class ReqAddSensitiveWord
{
    // 对齐 NestJS SysSensitiveWord @IsString word：必填
    [Required] [MaxLength(64)] public string Word { get; set; } = "";
    public string Status { get; set; } = "0";
}

// 编辑敏感词（Add + id）
public sealed class ReqUpdateSensitiveWord
{
    public int Id { get; set; }
    [MaxLength(64)] public string Word { get; set; } = "";
    public string Status { get; set; } = "0";
}

// 检测文本是否含敏感词
public sealed class ReqSensitiveTest
{
    public string Text { get; set; } = "";
}
