using SqlSugar;

namespace QAdmin.Entities;

// 代码生成字段表，等价 RuoYi gen_table_column（对照 migrate_pending.sql）
[SugarTable("gen_table_column")]
public class GenTableColumn : BaseEntity
{
    [SugarColumn(ColumnName = "column_id", IsPrimaryKey = true, IsIdentity = true)]
    public long ColumnId { get; set; }

    [SugarColumn(ColumnName = "table_id")]
    public long TableId { get; set; }

    [SugarColumn(ColumnName = "column_name", IsNullable = true)]
    public string ColumnName { get; set; } = "";

    [SugarColumn(ColumnName = "column_comment", IsNullable = true)]
    public string? ColumnComment { get; set; } = "";

    [SugarColumn(ColumnName = "column_type", IsNullable = true)]
    public string? ColumnType { get; set; } = "";

    // 保留 RuoYi 字段名 javaType（前端下拉值 Long/String/Integer/Double/BigDecimal/Date/Boolean），生成时映射为 TS 类型
    [SugarColumn(ColumnName = "java_type", IsNullable = true)]
    public string? JavaType { get; set; } = "String";

    [SugarColumn(ColumnName = "java_field", IsNullable = true)]
    public string? JavaField { get; set; } = "";

    [SugarColumn(ColumnName = "is_pk", IsNullable = true)]
    public string? IsPk { get; set; } = "0";

    [SugarColumn(ColumnName = "is_increment", IsNullable = true)]
    public string? IsIncrement { get; set; } = "0";

    [SugarColumn(ColumnName = "is_required", IsNullable = true)]
    public string? IsRequired { get; set; } = "0";

    [SugarColumn(ColumnName = "is_insert", IsNullable = true)]
    public string? IsInsert { get; set; } = "0";

    [SugarColumn(ColumnName = "is_edit", IsNullable = true)]
    public string? IsEdit { get; set; } = "0";

    [SugarColumn(ColumnName = "is_list", IsNullable = true)]
    public string? IsList { get; set; } = "0";

    [SugarColumn(ColumnName = "is_query", IsNullable = true)]
    public string? IsQuery { get; set; } = "0";

    [SugarColumn(ColumnName = "query_type", IsNullable = true)]
    public string? QueryType { get; set; } = "EQ";

    [SugarColumn(ColumnName = "html_type", IsNullable = true)]
    public string? HtmlType { get; set; } = "input";

    [SugarColumn(ColumnName = "dict_type", IsNullable = true)]
    public string? DictType { get; set; } = "";

    [SugarColumn(ColumnName = "sort")]
    public int Sort { get; set; }
}
