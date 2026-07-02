using SqlSugar;

namespace QAdmin.Entities;

// 社交账号与后台用户绑定关系（对齐 NestJS SocialUserBind，表 social_user_bind，程序关联）
[SugarTable("social_user_bind")]
public class SocialUserBind : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    // 后台用户编号
    [SugarColumn(ColumnName = "user_id")]
    public int UserId { get; set; }

    // 平台类型
    [SugarColumn(ColumnName = "client_type")]
    public string ClientType { get; set; } = "";

    // 社交用户编号
    [SugarColumn(ColumnName = "social_user_id")]
    public int SocialUserId { get; set; }
}
