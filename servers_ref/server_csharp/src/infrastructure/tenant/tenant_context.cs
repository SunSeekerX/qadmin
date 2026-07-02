namespace QAdmin.Infrastructure.Tenant;

// 带租户列的实体标记。SqlSugar 全局过滤器据此对所有 ITenantEntity 查询自动加 tenant_id 条件。
public interface ITenantEntity
{
    int TenantId { get; set; }
}

// 请求级租户上下文（AsyncLocal，随异步流自然隔离）。Enabled=false 时全局过滤器不挂，零开销零行为变化。
public static class TenantContext
{
    public static bool Enabled { get; set; }

    private static readonly AsyncLocal<int?> _tenantId = new();
    private static readonly AsyncLocal<bool?> _ignore = new();

    public static int? Current
    {
        get => _tenantId.Value;
        set => _tenantId.Value = value;
    }

    // 供 SqlSugar 全局过滤器读取（未设置按 0=平台租户）
    public static int CurrentTenantId => _tenantId.Value ?? 0;

    public static bool IsIgnore => _ignore.Value == true;

    // 在指定租户上下文中执行，结束后恢复旧值（等价 NestJS tenantContext.runWithTenant）
    public static async Task RunWithTenantAsync(int tenantId, Func<Task> fn)
    {
        var old = _tenantId.Value;
        var oldIgnore = _ignore.Value;
        _tenantId.Value = tenantId;
        _ignore.Value = false;
        try { await fn(); }
        finally
        {
            _tenantId.Value = old;
            _ignore.Value = oldIgnore;
        }
    }

    // 忽略租户过滤执行（保留当前 tenantId，但查询过滤视为关闭）
    public static async Task RunIgnoreAsync(Func<Task> fn)
    {
        var old = _tenantId.Value;
        var oldIgnore = _ignore.Value;
        _ignore.Value = true;
        try { await fn(); }
        finally
        {
            _tenantId.Value = old;
            _ignore.Value = oldIgnore;
        }
    }

    // raw SQL 租户条件（全局 QueryFilter 管不到裸 SQL，需手动拼）。alias 为 user 表别名（可含反引号）。
    public static string SqlAnd(string alias) => Enabled && !IsIgnore ? $" AND {alias}.tenant_id = {CurrentTenantId} " : "";
}
