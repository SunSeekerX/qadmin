using SqlSugar;

namespace QAdmin.Entities;

// 后台用户界面偏好（分页 pageSize 按位置记忆），对应 migrate_pending 的 sys_ui_pref
[SugarTable("sys_ui_pref")]
public class SysUiPref : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "user_id")]
    public int UserId { get; set; }

    [SugarColumn(ColumnName = "pagination", IsNullable = true)]
    public string? Pagination { get; set; }
}
