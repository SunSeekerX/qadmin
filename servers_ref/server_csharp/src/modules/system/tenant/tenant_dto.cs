using System.ComponentModel.DataAnnotations;

using QAdmin.Common;

namespace QAdmin.Modules.System;

// ========== 租户 ==========

// 新增租户（对齐 NestJS ReqAddTenantDto = Tenant 去 tenantId/contactUserId + username/password）
public class ReqAddTenant
{
    public string Name { get; set; } = "";
    public string ContactName { get; set; } = "";
    public string ContactMobile { get; set; } = "";
    // 绑定域名，可为 null（未绑定），service 层空串归一为 null 落库
    public string? Website { get; set; }
    public string Status { get; set; } = "0";
    public int PackageId { get; set; }
    public DateTime? ExpireTime { get; set; }
    public int AccountCount { get; set; }

    // 管理员账号
    public string Username { get; set; } = "";

    // 管理员密码
    public string Password { get; set; } = "";
}

// 编辑租户（对齐 NestJS ReqUpdateTenantDto = ReqAddTenantDto + tenantId）
public sealed class ReqUpdateTenant : ReqAddTenant
{
    public int TenantId { get; set; }
}

// 租户自助注册（公开，无需登录，对齐 NestJS ReqRegisterTenantDto）
public sealed class ReqRegisterTenant
{
    [Required] public string Uuid { get; set; } = "";
    [Required] public string Code { get; set; } = "";
    [Required] public string Name { get; set; } = "";
    public string? ContactName { get; set; }
    public string? ContactMobile { get; set; }
    [Required] public string Username { get; set; } = "";
    [Required] public string Password { get; set; } = "";
}

// 分页查询租户（对齐 NestJS ReqTenantListDto）
public sealed class ReqTenantList : PageQuery
{
    public string? Name { get; set; }
    public string? Status { get; set; }
}

// ========== 租户套餐 ==========

// 新增套餐（对齐 NestJS ReqAddPackageDto = TenantPackage 去 packageId）
public class ReqAddPackage
{
    // 对齐 NestJS SysTenantPackage @IsString name：必填
    [Required] public string Name { get; set; } = "";
    public string Status { get; set; } = "0";
    public List<int> MenuIds { get; set; } = new();
    public string Remark { get; set; } = "";
}

// 编辑套餐（对齐 NestJS ReqUpdatePackageDto = ReqAddPackageDto + packageId）
public sealed class ReqUpdatePackage : ReqAddPackage
{
    public int PackageId { get; set; }
}

// 分页查询套餐（对齐 NestJS ReqPackageListDto）
public sealed class ReqPackageList : PageQuery
{
    public string? Name { get; set; }
    public string? Status { get; set; }
}
