using SqlSugar;

namespace QAdmin.Entities;

[SugarTable("sys_post")]
public class SysPost : TenantBaseEntity
{
    [SugarColumn(ColumnName = "post_id", IsPrimaryKey = true, IsIdentity = true)]
    public int PostId { get; set; }

    [SugarColumn(ColumnName = "post_code")]
    public string PostCode { get; set; } = "";

    [SugarColumn(ColumnName = "post_name")]
    public string PostName { get; set; } = "";

    [SugarColumn(ColumnName = "post_sort")]
    public int PostSort { get; set; }

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    // 用户授权场景标记（非 DB 列）
    [SugarColumn(IsIgnore = true)]
    public bool? Flag { get; set; }
}
