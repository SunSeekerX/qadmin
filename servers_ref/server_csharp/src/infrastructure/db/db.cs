using SqlSugar;
using QAdmin.Config;
using QAdmin.Common;
using QAdmin.Infrastructure.Tenant;
using System.Text.Json;

namespace QAdmin.Infrastructure.Db;

// SqlSugar 客户端注册。显式列名映射，不依赖命名策略；不建表/不迁移（表由共享 init.sql 管理）。
public static class DbSetup
{
    public static void AddDb(this IServiceCollection services)
    {
        services.AddSingleton<ISqlSugarClient>(sp =>
        {
            var cfg = sp.GetRequiredService<AppConfig>();
            // SqlSugarScope 为每个线程建独立上下文副本，AOP/过滤器必须在构造回调里挂，
            // 否则只对构造线程生效、请求线程上下文拿不到（曾导致 base 列 NULL 归一/租户过滤全不触发）。
            var sugar = new SqlSugarScope(new ConnectionConfig
            {
                ConnectionString = cfg.Db.ConnectionString,
                DbType = DbType.MySql,
                IsAutoCloseConnection = true,
                ConfigureExternalServices = new ConfigureExternalServices
                {
                    // file_config.config 等 JSON 列显式走项目自己的 camelCase 序列化配置，
                    // 保证 allowSeparateTransferHost / basePath 等共享契约 key 与 NestJS/前端逐字一致
                    SerializeService = new SystemTextJsonSerializeService(),
                },
            }, db =>
            {
                // 多租户查询过滤器（仅 TenantEnable 时挂）：ITenantEntity 查询自动加 tenant_id=当前租户。
                if (cfg.App.TenantEnable)
                    db.QueryFilter.AddTableFilter<ITenantEntity>(it => TenantContext.IsIgnore || it.TenantId == TenantContext.CurrentTenantId);

                // base 列 create_by/update_by/remark 在 DB 为 NOT NULL DEFAULT ''，
                // 但实体映射可空、DTO 省略 remark 时 SqlSugar 会显式写入 NULL 触发约束报错
                // （对齐 NestJS：TypeORM 省略未设列由 DB 默认补 ''）。此处在写入边界把这三列 NULL 归一为 ''。
                // tenant_id 自动填充仅 TenantEnable 时生效。
                db.Aop.DataExecuting = (oldValue, e) =>
                {
                    if (e.OperationType is DataFilterType.InsertByObject or DataFilterType.UpdateByObject
                        && oldValue is null
                        && e.EntityColumnInfo.DbColumnName is "create_by" or "update_by" or "remark")
                    {
                        e.SetValue("");
                        return;
                    }
                    if (cfg.App.TenantEnable
                        && e.OperationType == DataFilterType.InsertByObject
                        && e.EntityColumnInfo.PropertyName == nameof(ITenantEntity.TenantId)
                        && e.EntityValue is ITenantEntity
                        && !TenantContext.IsIgnore
                        && Convert.ToInt32(oldValue ?? 0) == 0)
                    {
                        e.SetValue(TenantContext.CurrentTenantId);
                    }
                };
            });
            return sugar;
        });
    }
}

internal sealed class SystemTextJsonSerializeService : ISerializeService
{
    public string SerializeObject(object value) => JsonSerializer.Serialize(value, JsonConfig.Options);

    public string SugarSerializeObject(object value) => JsonSerializer.Serialize(value, JsonConfig.Options);

    public T DeserializeObject<T>(string value) => JsonSerializer.Deserialize<T>(value, JsonConfig.Options)!;
}
