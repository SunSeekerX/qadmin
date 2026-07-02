using SqlSugar;

namespace QAdmin.Entities;

[SugarTable("sys_config")]
public class SysConfig : BaseEntity
{
    [SugarColumn(ColumnName = "config_id", IsPrimaryKey = true, IsIdentity = true)]
    public int ConfigId { get; set; }

    [SugarColumn(ColumnName = "config_name")]
    public string ConfigName { get; set; } = "";

    [SugarColumn(ColumnName = "config_key")]
    public string ConfigKey { get; set; } = "";

    [SugarColumn(ColumnName = "config_value")]
    public string ConfigValue { get; set; } = "";

    [SugarColumn(ColumnName = "config_type")]
    public string ConfigType { get; set; } = "N";
}
