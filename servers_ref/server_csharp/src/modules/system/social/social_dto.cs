using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// 新增客户端（对齐 NestJS ReqAddSocialClientDto = OmitType(SocialClient, ['id'])，业务字段 + remark）
public class ReqAddSocialClient
{
    public string Name { get; set; } = "";
    [Required] public string Type { get; set; } = "";
    [Required] public string ClientId { get; set; } = "";
    [Required] public string ClientSecret { get; set; } = "";
    [Required] public string AuthorizeUrl { get; set; } = "";
    [Required] public string TokenUrl { get; set; } = "";
    [Required] public string UserInfoUrl { get; set; } = "";
    public string Scope { get; set; } = "";
    public string OpenidField { get; set; } = "id";
    public string NicknameField { get; set; } = "name";
    public string AvatarField { get; set; } = "avatar_url";
    public string Status { get; set; } = "0";
    public string Remark { get; set; } = "";
}

// 编辑客户端（带主键）
public sealed class ReqUpdateSocialClient : ReqAddSocialClient
{
    public int Id { get; set; }
}

// 分页查询客户端（name 模糊，status 精确）
public sealed class ReqSocialClientList : PageQuery
{
    public string? Name { get; set; }
    public string? Status { get; set; }
}

// 社交登录
public class ReqSocialLogin
{
    public string Type { get; set; } = "";
    public string Code { get; set; } = "";
    public string RedirectUri { get; set; } = "";
}

// 绑定第三方账号（= ReqSocialLogin）
public sealed class ReqSocialBind : ReqSocialLogin { }
