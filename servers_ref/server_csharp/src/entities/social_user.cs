using SqlSugar;

namespace QAdmin.Entities;

// 社交用户（第三方账号，对齐 NestJS SocialUser，表 social_user）
[SugarTable("social_user")]
public class SocialUser : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    // 平台类型
    [SugarColumn(ColumnName = "client_type")]
    public string ClientType { get; set; } = "";

    // 第三方唯一标识
    [SugarColumn(ColumnName = "openid")]
    public string Openid { get; set; } = "";

    [SugarColumn(ColumnName = "nickname")]
    public string Nickname { get; set; } = "";

    [SugarColumn(ColumnName = "avatar")]
    public string Avatar { get; set; } = "";

    // 原始用户信息 JSON（text NULL）
    [SugarColumn(ColumnName = "raw_info", IsNullable = true)]
    public string? RawInfo { get; set; }
}
