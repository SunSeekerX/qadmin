using SqlSugar;

namespace QAdmin.Entities;

[SugarTable("sys_dict_type")]
public class SysDictType : BaseEntity
{
    [SugarColumn(ColumnName = "dict_id", IsPrimaryKey = true, IsIdentity = true)]
    public int DictId { get; set; }

    [SugarColumn(ColumnName = "dict_name")]
    public string DictName { get; set; } = "";

    [SugarColumn(ColumnName = "dict_type")]
    public string DictType { get; set; } = "";

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";
}

[SugarTable("sys_dict_data")]
public class SysDictData : BaseEntity
{
    // 主键列名就叫 dict_data
    [SugarColumn(ColumnName = "dict_data", IsPrimaryKey = true, IsIdentity = true)]
    public int DictCode { get; set; }

    [SugarColumn(ColumnName = "dict_sort")]
    public int DictSort { get; set; }

    [SugarColumn(ColumnName = "dict_label")]
    public string DictLabel { get; set; } = "";

    [SugarColumn(ColumnName = "dict_value")]
    public string DictValue { get; set; } = "";

    [SugarColumn(ColumnName = "css_class", IsNullable = true)]
    public string? CssClass { get; set; }

    [SugarColumn(ColumnName = "list_class", IsNullable = true)]
    public string? ListClass { get; set; }

    [SugarColumn(ColumnName = "is_default")]
    public string IsDefault { get; set; } = "N";

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    // FK 列（snake_case）
    [SugarColumn(ColumnName = "dict_type_dict_id", IsNullable = true)]
    public int? DictTypeId { get; set; }

    // 前端契约字段 dictType（非 DB 列，JOIN 填充或前端传入）
    [SugarColumn(IsIgnore = true)]
    public string? DictType { get; set; }
}
