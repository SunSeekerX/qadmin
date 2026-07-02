using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;

namespace QAdmin.Modules.System;

// 参数配置服务（对齐 NestJS SysConfigService）
public sealed class ConfigService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;

    public ConfigService(ISqlSugarClient db, IConnectionMultiplexer mux)
    {
        _db = db;
        _mux = mux;
    }

    private IDatabase Redis => _mux.GetDatabase();

    // 配置变更后广播：INCR 版本号 → PUBLISH 通知（对齐 NestJS broadcastConfigChange）
    // 多后端共享 Redis，改配置必须 publish 让持 L1 内存缓存的后端失效。C# 无 L1 配置缓存，只做发布方。
    private async Task BroadcastConfigChangeAsync()
    {
        var version = await Redis.StringIncrementAsync(RedisKeys.ConfigVersion);
        await _mux.GetSubscriber().PublishAsync(RedisChannel.Literal(RedisKeys.ConfigRefreshChannel), version);
    }

    // 分页查询：configName/configKey 模糊，configType 精确，create_time 区间（endTime 含当天，按次日闭区间(<=)）
    // 对齐 NestJS findAndCount：where 之外无显式 orderBy
    public async Task<PageResult<SysConfig>> ListAsync(ReqConfigList req)
    {
        DateTime? begin = string.IsNullOrEmpty(req.BeginTime) ? null : TimeUtil.ParseBizTimeToUtc(req.BeginTime);
        DateTime? endNext = string.IsNullOrEmpty(req.EndTime) ? null : TimeUtil.BizDateNextDayUtc(req.EndTime);
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SysConfig>()
            .WhereIF(!string.IsNullOrEmpty(req.ConfigName), c => c.ConfigName.Contains(req.ConfigName!))
            .WhereIF(!string.IsNullOrEmpty(req.ConfigKey), c => c.ConfigKey.Contains(req.ConfigKey!))
            .WhereIF(!string.IsNullOrEmpty(req.ConfigType), c => c.ConfigType == req.ConfigType)
            .WhereIF(begin != null, c => c.CreateTime >= begin!.Value)
            .WhereIF(endNext != null, c => c.CreateTime <= endNext!.Value)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<SysConfig>(rows, total);
    }

    public async Task<SysConfig?> GetByIdAsync(int configId) =>
        await _db.Queryable<SysConfig>().InSingleAsync(configId);

    // 按 configKey 懒查参数值并缓存到 Redis（对齐 NestJS lazyFindByConfigKey）；找不到缓存空串
    public async Task<string> LazyFindByConfigKeyAsync(string configKey)
    {
        var key = RedisKeys.SysConfig(configKey);
        var cached = await Redis.StringGetAsync(key);
        if (!cached.IsNull) return cached!;
        var configValue = await _db.Queryable<SysConfig>()
            .Where(c => c.ConfigKey == configKey).Select(c => c.ConfigValue).FirstAsync() ?? "";
        await Redis.StringSetAsync(key, configValue);
        return configValue;
    }

    // 新增或修改：config_key 唯一（排除自身），重复抛错（对齐 NestJS addOrUpdate）
    public async Task AddOrUpdateAsync(ReqSaveConfig req, string operatorName)
    {
        var existing = req.ConfigId > 0 ? await GetByIdAsync(req.ConfigId) : null;
        var dup = await _db.Queryable<SysConfig>()
            .WhereIF(req.ConfigId > 0, c => c.ConfigId != req.ConfigId)
            .AnyAsync(c => c.ConfigKey == req.ConfigKey);
        if (dup) throw new ApiException("参数键值已存在，请更换");

        var now = TimeUtil.NowUtc;
        if (req.ConfigId > 0)
        {
            await _db.Updateable<SysConfig>()
                .SetColumns(c => new SysConfig
                {
                    ConfigName = req.ConfigName, ConfigKey = req.ConfigKey, ConfigValue = req.ConfigValue,
                    ConfigType = req.ConfigType, Remark = req.Remark, UpdateBy = operatorName, UpdateTime = now,
                })
                .Where(c => c.ConfigId == req.ConfigId).ExecuteCommandAsync();
        }
        else
        {
            var entity = new SysConfig
            {
                ConfigName = req.ConfigName, ConfigKey = req.ConfigKey, ConfigValue = req.ConfigValue,
                ConfigType = req.ConfigType, Remark = req.Remark,
                CreateBy = operatorName, UpdateBy = operatorName, CreateTime = now, UpdateTime = now,
            };
            await _db.Insertable(entity).ExecuteCommandAsync();
        }

        // 删配置缓存 key（改键时连旧 key 一起删）后广播变更（对齐 NestJS）
        if (existing != null && existing.ConfigKey != req.ConfigKey)
            await Redis.KeyDeleteAsync(RedisKeys.SysConfig(existing.ConfigKey));
        await Redis.KeyDeleteAsync(RedisKeys.SysConfig(req.ConfigKey));
        await BroadcastConfigChangeAsync();
    }

    // 按 id 批量硬删（对齐 NestJS delete）
    public async Task DeleteAsync(List<int> configIds)
    {
        var items = await _db.Queryable<SysConfig>().Where(c => configIds.Contains(c.ConfigId)).ToListAsync();
        await _db.Deleteable<SysConfig>().Where(c => configIds.Contains(c.ConfigId)).ExecuteCommandAsync();
        // 删配置缓存 key 后广播变更（对齐 NestJS）
        foreach (var item in items)
            await Redis.KeyDeleteAsync(RedisKeys.SysConfig(item.ConfigKey));
        await BroadcastConfigChangeAsync();
    }

    // 清除参数缓存：scan 删除 qadmin:sys:config:*（对齐 NestJS refreshCache）
    public async Task RefreshCacheAsync()
    {
        var server = _mux.GetServer(_mux.GetEndPoints()[0]);
        await foreach (var key in server.KeysAsync(pattern: RedisKeys.SysConfig("*")))
            await Redis.KeyDeleteAsync(key);
        // 跨后端一致（py/php/java/kotlin 同此）：刷新缓存后广播，通知持 L1 的后端失效
        await BroadcastConfigChangeAsync();
    }
}
