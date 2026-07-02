using System.Text.Json.Serialization;
using SqlSugar;

namespace QAdmin.Entities;

// 社交登录客户端配置（对齐 NestJS SocialClient，表 social_client，通用 OAuth2 字段可配）
[SugarTable("social_client")]
public class SocialClient : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    // 平台类型（github/gitee/dingtalk/wechat/custom 等）
    [SugarColumn(ColumnName = "type")]
    public string Type { get; set; } = "";

    [SugarColumn(ColumnName = "client_id")]
    public string ClientId { get; set; } = "";

    // OAuth clientSecret（凭据，出参不序列化，对齐 NestJS @Sensitive）
    [JsonIgnore]
    [SugarColumn(ColumnName = "client_secret")]
    public string ClientSecret { get; set; } = "";

    [SugarColumn(ColumnName = "authorize_url")]
    public string AuthorizeUrl { get; set; } = "";

    [SugarColumn(ColumnName = "token_url")]
    public string TokenUrl { get; set; } = "";

    [SugarColumn(ColumnName = "user_info_url")]
    public string UserInfoUrl { get; set; } = "";

    [SugarColumn(ColumnName = "scope")]
    public string Scope { get; set; } = "";

    // 用户信息里 openid 的字段名（如 id/openid/unionid）
    [SugarColumn(ColumnName = "openid_field")]
    public string OpenidField { get; set; } = "id";

    // 用户信息里昵称的字段名
    [SugarColumn(ColumnName = "nickname_field")]
    public string NicknameField { get; set; } = "name";

    // 用户信息里头像的字段名
    [SugarColumn(ColumnName = "avatar_field")]
    public string AvatarField { get; set; } = "avatar_url";

    // 状态（0正常 1停用）
    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";
}
