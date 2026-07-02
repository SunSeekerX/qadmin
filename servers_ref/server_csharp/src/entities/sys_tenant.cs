using SqlSugar;

namespace QAdmin.Entities;

// 租户表，自身不隔离，仅平台超管可操作（对齐 NestJS Tenant）
[SugarTable("sys_tenant")]
public class SysTenant : BaseEntity
{
    // 系统内置租户的套餐编号标识
    public const int PackageIdSystem = 0;

    [SugarColumn(ColumnName = "tenant_id", IsPrimaryKey = true, IsIdentity = true)]
    public int TenantId { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    [SugarColumn(ColumnName = "contact_name")]
    public string ContactName { get; set; } = "";

    [SugarColumn(ColumnName = "contact_mobile")]
    public string ContactMobile { get; set; } = "";

    // 绑定域名（migrate_pending 用 ALTER 追加，varchar(63) NOT NULL DEFAULT ''），登录页按域名定位租户
    // 未绑定域名存 NULL（不存 ""）：init.sql website DEFAULT NULL + UNIQUE KEY，MySQL 唯一键允许多 NULL 但不允许多 ""（对齐 NestJS website||null）
    [SugarColumn(ColumnName = "website")]
    public string? Website { get; set; }

    [SugarColumn(ColumnName = "contact_user_id", IsNullable = true)]
    public int? ContactUserId { get; set; }

    [SugarColumn(ColumnName = "status")]
    public string Status { get; set; } = "0";

    [SugarColumn(ColumnName = "package_id")]
    public int PackageId { get; set; }

    [SugarColumn(ColumnName = "expire_time", IsNullable = true)]
    public DateTime? ExpireTime { get; set; }

    [SugarColumn(ColumnName = "account_count")]
    public int AccountCount { get; set; }

    [SugarColumn(ColumnName = "del_flag")]
    public string DelFlag { get; set; } = "0";
}
