using System.Text.Json;
using Microsoft.AspNetCore.Mvc;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Infrastructure.Redis;
using QAdmin.Middleware;
using QAdmin.Modules.System;

namespace QAdmin.Modules.Monitor;

// 缓存监控：Redis INFO 总览 + 按缓存分组 SCAN 浏览/删除 key。
// 参考 server_go monitor_handler.go(CacheXxx)；SCAN 用 IServer.KeysAsync（底层 SCAN，禁用 KEYS）。
[ApiController]
[Route("monitor/cache")]
public sealed class CacheController : ControllerBase
{
    private readonly IConnectionMultiplexer _mux;
    private readonly MonitorInfoService _info;

    public CacheController(IConnectionMultiplexer mux, MonitorInfoService info)
    {
        _mux = mux;
        _info = info;
    }

    private IDatabase Db => _mux.GetDatabase();
    private IServer Server => _mux.GetServer(_mux.GetEndPoints()[0]);

    // key 必须落在受管理分组前缀内，否则拒绝——防绕过 UI 直接读/删任意 key（如分布式锁/他应用 key）破坏运行态（对齐 NestJS assertCacheKey）
    private void AssertManagedKey(string cacheKey)
    {
        foreach (var patterns in CachePatterns.Values)
            foreach (var pattern in patterns)
                if (cacheKey.StartsWith(pattern.TrimEnd('*'), StringComparison.Ordinal)) return;
        throw BizErrors.BizError("FORBIDDEN");
    }

    // 缓存分组 → SCAN 模式（逐字对齐 NestJS/Go：qadmin:admin/captcha/sys 应用缓存，worker 用 qadmin:worker:*）
    private static readonly Dictionary<string, string[]> CachePatterns = new(StringComparer.OrdinalIgnoreCase)
    {
        ["admin"] = new[] { "qadmin:admin:*", "qadmin:captcha:*", "qadmin:sys:*" },
        ["workers"] = new[] { RedisKeys.Workers, "qadmin:worker:*" },
    };

    // 清空全部时的受管理前缀：仅登录态/配置缓存，排除 workers/lock 等运行态协同 key（对齐 NestJS/Go clearCacheAll）
    private static readonly string[] AllManagedPatterns =
    {
        "qadmin:admin:*", "qadmin:captcha:*", "qadmin:sys:*",
    };

    // ========== 总览 ==========

    [HttpGet]
    [RequiresPermissions("monitor:cache:list")]
    public async Task<object> Overview() => new { data = await _info.GetRedisInfoAsync() };

    // ========== 分组名 ==========

    [HttpGet("getNames")]
    [RequiresPermissions("monitor:cache:list")]
    public object GetNames()
    {
        var names = CachePatterns.Keys.Select(name => new { cacheName = name, remark = name }).ToList();
        return new { data = names };
    }

    // ========== 分组下的 key 列表 ==========

    [HttpGet("getKeys/{cacheName}")]
    [RequiresPermissions("monitor:cache:list")]
    public async Task<object> GetKeys(string cacheName)
    {
        // 对齐 NestJS getKeys：按 `{cacheName}:*` 直接 SCAN（cacheName 为 key 前缀段，任意前缀均可）。
        // 预定义分组（admin/workers）用其多 pattern 集合，其余前缀退化为单 pattern。
        var patterns = CachePatterns.TryGetValue(cacheName, out var ps) ? ps : new[] { $"{cacheName}:*" };
        var keys = new HashSet<string>();
        foreach (var pattern in patterns)
            await foreach (var key in Server.KeysAsync(pattern: pattern, pageSize: 200))
                keys.Add(key.ToString());
        return new { data = keys.ToList() };
    }

    // ========== 单个 key 的值 ==========

    [HttpGet("getValue/{cacheName}/{*cacheKey}")]
    [RequiresPermissions("monitor:cache:list")]
    public async Task<object> GetValue(string cacheName, string cacheKey)
    {
        if (string.IsNullOrEmpty(cacheName) || string.IsNullOrEmpty(cacheKey))
            throw new ApiException("参数错误");
        AssertManagedKey(cacheKey);

        var type = await Db.KeyTypeAsync(cacheKey);
        if (type == RedisType.None) throw new ApiException("缓存不存在");

        string value;
        switch (type)
        {
            case RedisType.String:
                value = (await Db.StringGetAsync(cacheKey)).ToString();
                break;
            case RedisType.Hash:
                var entries = await Db.HashGetAllAsync(cacheKey);
                value = JsonSerializer.Serialize(
                    entries.ToDictionary(e => e.Name.ToString(), e => e.Value.ToString()),
                    JsonConfig.Options);
                break;
            case RedisType.List:
                var listVals = await Db.ListRangeAsync(cacheKey, 0, 99);
                value = JsonSerializer.Serialize(listVals.Select(v => v.ToString()), JsonConfig.Options);
                break;
            case RedisType.Set:
                var setVals = await Db.SetMembersAsync(cacheKey);
                value = JsonSerializer.Serialize(setVals.Select(v => v.ToString()), JsonConfig.Options);
                break;
            case RedisType.SortedSet:
                var zsetVals = await Db.SortedSetRangeByRankWithScoresAsync(cacheKey, 0, 99);
                value = JsonSerializer.Serialize(
                    zsetVals.Select(z => new { member = z.Element.ToString(), score = z.Score }),
                    JsonConfig.Options);
                break;
            default:
                value = type.ToString();
                break;
        }

        return new { data = new { cacheName, cacheKey, cacheValue = value } };
    }

    // ========== 清空某分组 ==========

    [HttpDelete("clearCacheName/{cacheName}")]
    [RequiresPermissions("monitor:cache:remove")]
    [Log("缓存管理", BusinessType.Clean)]
    public async Task<object?> ClearCacheName(string cacheName)
    {
        if (CachePatterns.TryGetValue(cacheName, out var patterns))
            await DeleteByPatternsAsync(patterns);
        return null;
    }

    // ========== 删除单个 key ==========

    [HttpDelete("clearCacheKey/{*cacheKey}")]
    [RequiresPermissions("monitor:cache:remove")]
    [Log("缓存管理", BusinessType.Clean)]
    public async Task<object?> ClearCacheKey(string cacheKey)
    {
        if (string.IsNullOrEmpty(cacheKey)) return null;
        AssertManagedKey(cacheKey);
        await Db.KeyDeleteAsync(cacheKey);
        return null;
    }

    // ========== 清空全部（仅受管理前缀） ==========

    [HttpDelete("clearCacheAll")]
    [RequiresPermissions("monitor:cache:remove")]
    [Log("缓存管理", BusinessType.Clean)]
    public async Task<object?> ClearCacheAll()
    {
        await DeleteByPatternsAsync(AllManagedPatterns);
        return null;
    }

    // 按模式 SCAN 并批量删除（KeysAsync 底层走 SCAN）
    private async Task DeleteByPatternsAsync(string[] patterns)
    {
        foreach (var pattern in patterns)
        {
            var keys = new List<RedisKey>();
            await foreach (var key in Server.KeysAsync(pattern: pattern, pageSize: 500))
                keys.Add(key);
            if (keys.Count > 0) await Db.KeyDeleteAsync(keys.ToArray());
        }
    }
}
