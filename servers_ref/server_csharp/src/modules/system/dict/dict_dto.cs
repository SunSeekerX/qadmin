using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// 字典类型分页查询（过滤 dictName/dictType/status + 时间区间）
public sealed class ReqDictTypeList : PageQuery
{
    public string? DictName { get; set; }
    public string? DictType { get; set; }
    public string? Status { get; set; }
    public string? BeginTime { get; set; }
    public string? EndTime { get; set; }
}

// 新增/编辑字典类型
public sealed class ReqDictType
{
    public int DictId { get; set; }
    [Required] public string DictName { get; set; } = "";
    [Required] [MaxLength(100)] public string DictType { get; set; } = "";
    public string Status { get; set; } = "0";
    public string Remark { get; set; } = "";
}

// 字典数据分页查询（list 总带 dictType，过滤 dictLabel/status）
public sealed class ReqDictDataList : PageQuery
{
    // 对齐 NestJS ReqSysDictDataListDto：dictType 必填
    [Required] public string DictType { get; set; } = "";
    public string? DictLabel { get; set; }
    public string? Status { get; set; }
}

// 新增/编辑字典数据（前端传 dictType 字符串，服务端解析为 FK dict_type_dict_id）
public sealed class ReqDictData
{
    public int DictCode { get; set; }
    public int DictSort { get; set; }
    [Required] public string DictLabel { get; set; } = "";
    [Required] public string DictValue { get; set; } = "";
    [Required] public string DictType { get; set; } = "";
    public string? CssClass { get; set; }
    public string? ListClass { get; set; }
    public string IsDefault { get; set; } = "N";
    public string Status { get; set; } = "0";
    public string Remark { get; set; } = "";
}
