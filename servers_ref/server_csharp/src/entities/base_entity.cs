using SqlSugar;

namespace QAdmin.Entities;

// 公共列：对齐 NestJS BaseEntity。时间由代码显式控制（INSERT 设两者，UPDATE 设 update_time）。
public abstract class BaseEntity
{
    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }

    [SugarColumn(ColumnName = "update_time")]
    public DateTime UpdateTime { get; set; }

    [SugarColumn(ColumnName = "create_by", IsNullable = true)]
    public string? CreateBy { get; set; }

    [SugarColumn(ColumnName = "update_by", IsNullable = true)]
    public string? UpdateBy { get; set; }

    [SugarColumn(ColumnName = "remark", IsNullable = true)]
    public string? Remark { get; set; }
}

// 带租户列：user/role/dept/post/notice（migrate_pending 加的 tenant_id，默认 0=平台）
// 实现 ITenantEntity → SqlSugar 全局过滤器在 TenantEnable 时自动按当前租户过滤/写入
public abstract class TenantBaseEntity : BaseEntity, QAdmin.Infrastructure.Tenant.ITenantEntity
{
    [SugarColumn(ColumnName = "tenant_id")]
    public int TenantId { get; set; }
}
