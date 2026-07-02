using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// 参数列表查询（对齐 NestJS ReqConfigListDto）
public sealed class ReqConfigList : PageQuery
{
    public string? ConfigName { get; set; }
    public string? ConfigKey { get; set; }
    public string? ConfigType { get; set; }
    public string? BeginTime { get; set; }
    public string? EndTime { get; set; }
}

// 新增/修改参数
public sealed class ReqSaveConfig
{
    public int ConfigId { get; set; }
    [Required] public string ConfigName { get; set; } = "";
    [Required] [MaxLength(100)] public string ConfigKey { get; set; } = "";
    [Required] [MaxLength(500)] public string ConfigValue { get; set; } = "";
    [RegularExpression("^[YN]$")] public string ConfigType { get; set; } = "N";
    public string Remark { get; set; } = "";
}
