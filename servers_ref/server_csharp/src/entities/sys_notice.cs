using SqlSugar;

namespace QAdmin.Entities;

[SugarTable("sys_notice")]
public class SysNotice : TenantBaseEntity
{
    [SugarColumn(ColumnName = "notice_id", IsPrimaryKey = true, IsIdentity = true)]
    public int NoticeId { get; set; }

    [SugarColumn(ColumnName = "notice_title")]
    public string NoticeTitle { get; set; } = "";

    [SugarColumn(ColumnName = "notice_type")]
    public string NoticeType { get; set; } = "";

    [SugarColumn(ColumnName = "notice_content", IsNullable = true)]
    public string? NoticeContent { get; set; }

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";
}
