using SqlSugar;
using QAdmin.Entities;

namespace QAdmin.Entities;

// 敏感词表，等价芋道 sensitive_word（全局共享，不隔离租户）。对齐 migrate_pending CREATE TABLE。
[SugarTable("sensitive_word")]
public class SensitiveWord : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "word")]
    public string Word { get; set; } = "";

    // 状态（0正常 1停用）
    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";
}
