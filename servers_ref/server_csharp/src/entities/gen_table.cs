using SqlSugar;

namespace QAdmin.Entities;

// 代码生成业务表，等价 RuoYi gen_table（对照 migrate_pending.sql）
[SugarTable("gen_table")]
public class GenTable : BaseEntity
{
    [SugarColumn(ColumnName = "table_id", IsPrimaryKey = true, IsIdentity = true)]
    public long TableId { get; set; }

    [SugarColumn(ColumnName = "table_name")]
    public string TableName { get; set; } = "";

    [SugarColumn(ColumnName = "table_comment")]
    public string TableComment { get; set; } = "";

    [SugarColumn(ColumnName = "class_name")]
    public string ClassName { get; set; } = "";

    [SugarColumn(ColumnName = "tpl_category", IsNullable = true)]
    public string? TplCategory { get; set; } = "crud";

    [SugarColumn(ColumnName = "package_name", IsNullable = true)]
    public string? PackageName { get; set; } = "";

    [SugarColumn(ColumnName = "module_name", IsNullable = true)]
    public string? ModuleName { get; set; } = "";

    [SugarColumn(ColumnName = "business_name", IsNullable = true)]
    public string? BusinessName { get; set; } = "";

    [SugarColumn(ColumnName = "function_name", IsNullable = true)]
    public string? FunctionName { get; set; } = "";

    [SugarColumn(ColumnName = "function_author", IsNullable = true)]
    public string? FunctionAuthor { get; set; } = "";

    [SugarColumn(ColumnName = "gen_type", IsNullable = true)]
    public string? GenType { get; set; } = "0";

    [SugarColumn(ColumnName = "gen_path", IsNullable = true)]
    public string? GenPath { get; set; } = "/";

    [SugarColumn(ColumnName = "parent_menu_id", IsNullable = true)]
    public long? ParentMenuId { get; set; }

    [SugarColumn(ColumnName = "tree_code", IsNullable = true)]
    public string? TreeCode { get; set; } = "";

    [SugarColumn(ColumnName = "tree_parent_code", IsNullable = true)]
    public string? TreeParentCode { get; set; } = "";

    [SugarColumn(ColumnName = "tree_name", IsNullable = true)]
    public string? TreeName { get; set; } = "";

    [SugarColumn(ColumnName = "sub_table_name", IsNullable = true)]
    public string? SubTableName { get; set; } = "";

    [SugarColumn(ColumnName = "sub_table_fk_name", IsNullable = true)]
    public string? SubTableFkName { get; set; } = "";

    // 非持久化：getInfo 时挂载字段列表，供前端编辑/生成
    [SugarColumn(IsIgnore = true)]
    public List<GenTableColumn>? Columns { get; set; }
}
