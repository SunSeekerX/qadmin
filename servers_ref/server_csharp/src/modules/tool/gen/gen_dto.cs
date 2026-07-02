using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.Tool;

// 已导入生成表列表查询
public sealed class ReqGenTableList : PageQuery
{
    public string? TableName { get; set; }
    public string? TableComment { get; set; }
}

// DB 待导入表列表查询
public sealed class ReqDbTableList : PageQuery
{
    public string? TableName { get; set; }
    public string? TableComment { get; set; }
}

// 修改生成配置（表 + 字段）。继承 GenTable，含 columns 列表，对齐 NestJS UpdateGenTableDto
public sealed class UpdateGenTable : GenTable
{
    // 与基类 Columns（IsIgnore）同名属性，反序列化 body 时填充；service 用本字段
}
