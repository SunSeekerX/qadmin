using System.Text.Json;
using System.Text.RegularExpressions;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Infrastructure.Redis;
using QAdmin.Infrastructure.Tenant;
using QAdmin.Modules.System;

namespace QAdmin.Modules.Biz;

// 代理池后台。权威：NestJS proxy_pool.service.ts。
// 架构说明：C# 不转发代理流量、无内存路由引擎（alias-table/熔断/agent 缓存属转发引擎，由 NestJS/Go/Rust 承担）。
// 本端只做「管理后台 + 跨后端契约维护」：
//   每次写操作 → 改 MySQL（真值源）→ 同步 qadmin:proxy:configs/groups/group:members 三套结构 →
//   INCR qadmin:proxy:route:version → PUBLISH qadmin:proxy:config-changed <version>。
//   其他后端的路由引擎据此 reload。MySQL 为唯一真值源，Redis 这三套结构是缓存（丢了可从 DB 重建）。
public sealed class ProxyService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;

    public ProxyService(ISqlSugarClient db, IConnectionMultiplexer mux)
    {
        _db = db;
        _mux = mux;
    }

    private IDatabase Redis => _mux.GetDatabase();

    // 全局传输配置 / 健康检查配置存于 biz_proxy_config，config_key 区分
    private const string TransportConfigKey = "transport";

    // 单实例锁 token 前缀（共享 Redis 多后端唯一）
    private static readonly string ShardId = $"csharp_{Environment.MachineName}_{Environment.ProcessId}";

    // url 校验（与 NestJS createMany 逐字一致）
    private static readonly Regex ProxyUrlRegex = new(
        @"^(https?|socks5\+tls|socks5h|socks5):\/\/([^:@]+:[^:@]+@)?[^:/?#]+:\d+$",
        RegexOptions.IgnoreCase | RegexOptions.Compiled);

    // ========== 跨后端契约：发布配置变更 ==========

    // INCR route:version 后 PUBLISH config-changed <version>。每个写路径最后调用。
    public async Task PublishConfigChangedAsync()
    {
        var version = await Redis.StringIncrementAsync(ProxyKeys.RouteVersion);
        await Redis.PublishAsync(RedisChannel.Literal(ProxyKeys.ConfigChangedChannel), version.ToString());
    }

    // 构建 ProxyStaticConfig（写 configs Hash 的 JSON 值）
    internal static ProxyStaticConfig BuildStaticConfig(BizProxy p, List<int> groupIds) => new()
    {
        Id = p.Id,
        TenantId = p.TenantId,
        Name = p.Name,
        Url = p.Url,
        Status = p.Status,
        IsHealthy = p.IsHealthy == 1,
        BaseWeight = p.BaseWeight,
        Tier = p.Tier,
        GroupIds = groupIds,
        SoftConcurrencyLimit = p.SoftConcurrencyLimit,
        HardConcurrencyLimit = p.HardConcurrencyLimit,
        TransportConfig = p.TransportConfig,
        ExpiresAtMs = p.ExpiresAt.HasValue ? new DateTimeOffset(DateTime.SpecifyKind(p.ExpiresAt.Value, DateTimeKind.Utc)).ToUnixTimeMilliseconds() : null,
        FallbackMode = string.IsNullOrEmpty(p.FallbackMode) ? "none" : p.FallbackMode,
        BackupProxyId = p.BackupProxyId,
        ExpiryWarnDays = p.ExpiryWarnDays,
    };

    // 把单个代理（+ 其分组）写入 configs Hash
    private async Task SyncSingleProxyToRedisAsync(int id)
    {
        var p = await _db.Queryable<BizProxy>().InSingleAsync(id);
        if (p == null) return;
        var groupIds = await ReadProxyGroupIdsAsync(id);
        var json = JsonSerializer.Serialize(BuildStaticConfig(p, groupIds), JsonConfig.Options);
        await Redis.HashSetAsync(ProxyKeys.Configs, id.ToString(), json);
    }

    // sanitizeTransportConfig：去除 null 字段；全空 → null（不存）
    private static TransportConfig? Sanitize(TransportConfig? c)
    {
        if (c == null) return null;
        var has = c.TcpNoDelay != null || c.TcpKeepAlive != null || c.TcpKeepAliveInitialDelay != null
            || c.Connections != null || c.Pipelining != null || c.AllowH2 != null
            || c.KeepAliveTimeout != null || c.KeepAliveMaxTimeout != null || c.HeadersTimeout != null
            || c.BodyTimeout != null || c.SocksTimeout != null || c.MaxCachedSessions != null
            || c.TlsFingerprintProfileId != null || c.SocksTlsVerify != null;
        return has ? c : null;
    }

    // ========== 分组写锁（delete/deleteMany/deleteGroup/setProxyGroups 用） ==========

    private async Task WithGroupWriteLockAsync(Func<Task> fn)
    {
        var token = $"{ShardId}:{DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()}";
        var ok = await Redis.StringSetAsync(ProxyKeys.GroupWriteLock, token, TimeSpan.FromMilliseconds(ProxyKeyTtl.GroupWriteLockMs), When.NotExists);
        if (!ok) throw new ApiException("分组操作正在进行中，请稍后重试");
        try { await fn(); }
        finally
        {
            const string release = "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('del',KEYS[1]) else return 0 end";
            try { await Redis.ScriptEvaluateAsync(release, new RedisKey[] { ProxyKeys.GroupWriteLock }, new RedisValue[] { token }); }
            catch (Exception e) { Serilog.Log.ForContext<ProxyService>().Warning(e, "释放分组写锁失败"); }
        }
    }

    // ========== 页面初始化数据 ==========

    public async Task<object> GetInitDataAsync(ProxyHealthService healthSvc)
    {
        var proxies = await _db.Queryable<BizProxy>().OrderBy(t => t.Id, OrderByType.Desc).ToListAsync();
        var groups = await _db.Queryable<BizProxyGroup>().OrderBy(t => t.Sort).OrderBy(t => t.Id).ToListAsync();
        var rels = await _db.Queryable<BizProxyGroupRel>().ToListAsync();
        var proxyGroups = new Dictionary<int, List<int>>();
        foreach (var rel in rels)
        {
            if (!proxyGroups.TryGetValue(rel.ProxyId, out var list)) { list = new List<int>(); proxyGroups[rel.ProxyId] = list; }
            list.Add(rel.GroupId);
        }
        return new
        {
            proxies = new { rows = proxies, total = proxies.Count },
            groups = new { rows = groups },
            proxyGroups,
            healthCheckConfig = await healthSvc.GetConfigAsync(),
            transportConfig = await GetTransportConfigAsync(),
        };
    }

    // ========== 路由表状态（调试）==========
    // C# 无内存路由引擎，version 取 Redis route:version，其余为 0/空。
    public async Task<object> GetRouteStatsAsync()
    {
        var version = (long?)await Redis.StringGetAsync(ProxyKeys.RouteVersion) ?? 0;
        return new
        {
            workerId = ShardId,
            version,
            routeTableSize = 0,
            fallbackTableSize = 0,
            proxyStatesSize = 0,
            contextKeys = Array.Empty<string>(),
        };
    }

    // ========== 代理 CRUD ==========

    // 列表：name like / status / isHealthy 过滤（忽略 groupId，对齐 NestJS），id DESC。
    // pageNum 与 pageSize 都为空 → 返回全部。
    public async Task<(List<BizProxy> list, int total)> FindAllAsync(ReqQueryProxy q)
    {
        var query = _db.Queryable<BizProxy>()
            .WhereIF(!string.IsNullOrEmpty(q.Name), t => t.Name.Contains(q.Name!))
            .WhereIF(q.Status != null, t => t.Status == q.Status!.Value)
            .WhereIF(q.IsHealthy != null, t => t.IsHealthy == q.IsHealthy!.Value)
            .OrderBy(t => t.Id, OrderByType.Desc);

        if (!(q.PageNum.HasValue && q.PageNum != 0) && !(q.PageSize.HasValue && q.PageSize != 0))
        {
            var all = await query.ToListAsync();
            return (all, all.Count);
        }
        RefAsync<int> total = 0;
        var pageNum = q.PageNum is > 0 ? q.PageNum.Value : 1;
        var pageSize = q.PageSize is > 0 ? q.PageSize.Value : 10;
        var rows = await query.ToPageListAsync(pageNum, pageSize, total);
        return (rows, total);
    }

    public async Task<BizProxy> FindByIdAsync(int id) => await _db.Queryable<BizProxy>().InSingleAsync(id)
        ?? throw BizErrors.BizError("NOT_FOUND");

    private async Task RequireProxyIdsAsync(List<int> ids)
    {
        if (ids.Count > 0 && await _db.Queryable<BizProxy>().Where(t => ids.Contains(t.Id)).CountAsync() != ids.Distinct().Count())
            throw BizErrors.BizError("NOT_FOUND");
    }

    private async Task ValidateReferencesAsync(int? backupId, int? profileId)
    {
        if (backupId is > 0) await FindByIdAsync(backupId.Value);
        if (profileId is > 0 && !await ProxyTenant.TlsQuery(_db, true).Where(t => t.Id == profileId.Value).AnyAsync())
            throw BizErrors.BizError("NOT_FOUND");
    }

    // 业务时区字符串 → UTC；空串 → 清除（null）；未传 → 不变（返回 (set, value)）
    private static (bool set, DateTime? value) NormalizeExpiry(string? expiresAt)
    {
        if (expiresAt == null) return (false, null);
        if (expiresAt.Trim().Length == 0) return (true, null);
        return (true, TimeUtil.ParseBizTimeToUtc(expiresAt));
    }

    public async Task<BizProxy> CreateAsync(ReqCreateProxy dto, string operatorName)
    {
        await ValidateReferencesAsync(dto.BackupProxyId, dto.TransportConfig?.TlsFingerprintProfileId);
        var now = TimeUtil.NowUtc;
        var (expSet, expVal) = NormalizeExpiry(dto.ExpiresAt);
        var p = new BizProxy
        {
            TenantId = ProxyTenant.Id,
            Name = dto.Name,
            Url = dto.Url,
            TransportConfig = Sanitize(dto.TransportConfig),
            FallbackMode = dto.FallbackMode ?? "none",
            ExpiresAt = expSet ? expVal : null,
            BackupProxyId = dto.BackupProxyId,
            ExpiryWarnDays = dto.ExpiryWarnDays ?? 0,
            CreateBy = operatorName,
            UpdateBy = operatorName,
            CreateTime = now,
            UpdateTime = now,
        };
        // baseWeight/tier 缺省走 DB 默认（30/3），仅显式传入时覆盖
        if (dto.BaseWeight != null) p.BaseWeight = dto.BaseWeight.Value;
        if (dto.Tier != null) p.Tier = dto.Tier.Value;
        p.Id = await _db.Insertable(p).ExecuteReturnIdentityAsync();
        await SyncSingleProxyToRedisAsync(p.Id);
        await PublishConfigChangedAsync();
        return p;
    }

    public async Task<object> CreateManyAsync(List<ReqCreateProxyItem> items)
    {
        var errors = new List<object>();
        var valid = new List<ReqCreateProxyItem>();
        if (items.Count == 0) return new { created = 0, failed = 0, createdIds = new List<int>(), errors };
        for (var i = 0; i < items.Count; i++)
        {
            var url = (items[i].Url ?? "").Trim();
            if (url.Length == 0) { errors.Add(new { index = i, url = items[i].Url, reason = "URL 为空" }); continue; }
            if (!ProxyUrlRegex.IsMatch(url)) { errors.Add(new { index = i, url, reason = "URL 格式错误，需要 protocol://host:port" }); continue; }
            valid.Add(new ReqCreateProxyItem { Name = items[i].Name, Url = url });
        }
        if (valid.Count == 0) return new { created = 0, failed = errors.Count, createdIds = new List<int>(), errors };

        var now = TimeUtil.NowUtc;
        // 取插入前最大 id，批量 INSERT 后按 id > maxId 反查本批新行（不依赖 datetime 精度/url 去重）
        var maxId = await _db.Queryable<BizProxy>().MaxAsync(t => (int?)t.Id) ?? 0;
        var entities = valid.Select(v => new BizProxy { TenantId = ProxyTenant.Id, Name = v.Name, Url = v.Url, CreateTime = now, UpdateTime = now }).ToList();
        await _db.Insertable(entities).ExecuteCommandAsync();
        var createdIds = await _db.Queryable<BizProxy>().Where(t => t.Id > maxId).Select(t => t.Id).ToListAsync();
        foreach (var id in createdIds) await SyncSingleProxyToRedisAsync(id);
        await PublishConfigChangedAsync();
        return new { created = valid.Count, failed = errors.Count, createdIds, errors };
    }

    public async Task UpdateAsync(int id, ReqUpdateProxy dto, string operatorName)
    {
        var p = await FindByIdAsync(id);
        await ValidateReferencesAsync(dto.BackupProxyId, dto.TransportConfig?.TlsFingerprintProfileId);
        if (dto.Name != null) p.Name = dto.Name;
        if (dto.Url != null) p.Url = dto.Url;
        if (dto.Status != null) p.Status = dto.Status.Value;
        if (dto.BaseWeight != null) p.BaseWeight = dto.BaseWeight.Value;
        if (dto.Tier != null) p.Tier = dto.Tier.Value;
        if (dto.TransportConfig != null) p.TransportConfig = Sanitize(dto.TransportConfig);
        if (dto.FallbackMode != null) p.FallbackMode = dto.FallbackMode;
        if (dto.BackupProxyId != null) p.BackupProxyId = dto.BackupProxyId;
        if (dto.ExpiryWarnDays != null) p.ExpiryWarnDays = dto.ExpiryWarnDays.Value;
        var (expSet, expVal) = NormalizeExpiry(dto.ExpiresAt);
        if (expSet) p.ExpiresAt = expVal;
        p.UpdateBy = operatorName;
        p.UpdateTime = TimeUtil.NowUtc;
        await _db.Updateable(p).PageSize(1).EnableQueryFilter().ExecuteCommandAsync();
        await SyncSingleProxyToRedisAsync(id);
        await PublishConfigChangedAsync();
    }

    public async Task DeleteAsync(int id) => await WithGroupWriteLockAsync(async () =>
    {
        await FindByIdAsync(id);
        await _db.Deleteable<BizProxyGroupRel>().EnableQueryFilter().Where(t => t.ProxyId == id).ExecuteCommandAsync();
        await _db.Deleteable<BizProxy>().EnableQueryFilter().Where(t => t.Id == id).ExecuteCommandAsync();
        await Redis.HashDeleteAsync(ProxyKeys.Configs, id.ToString());
        await PublishConfigChangedAsync();
    });

    public async Task DeleteManyAsync(List<int> ids)
    {
        if (ids.Count == 0) return;
        await WithGroupWriteLockAsync(async () =>
        {
            await RequireProxyIdsAsync(ids);
            await _db.Deleteable<BizProxyGroupRel>().EnableQueryFilter().Where(t => ids.Contains(t.ProxyId)).ExecuteCommandAsync();
            await _db.Deleteable<BizProxy>().EnableQueryFilter().Where(t => ids.Contains(t.Id)).ExecuteCommandAsync();
            await Redis.HashDeleteAsync(ProxyKeys.Configs, ids.Select(i => (RedisValue)i.ToString()).ToArray());
            await PublishConfigChangedAsync();
        });
    }

    // per-context 运行态统计：读 qadmin:proxy:stats:{id}:* Hash（运行态由转发引擎写，C# 只读展示）。
    public async Task<object> GetProxyContextStatsAsync(int id)
    {
        await FindByIdAsync(id);
        var prefix = ProxyKeys.StatsPrefix + id + ":";
        var keys = (await Redis.SortedSetRangeByRankAsync(ProxyKeys.StatsKeys(id)))
            .Select(v => v.ToString()).Where(k => k.StartsWith(prefix, StringComparison.Ordinal)
                && !k.EndsWith(ProxyKeys.StatsProbeSuffix, StringComparison.Ordinal)).ToList();
        var stats = new List<object>();
        var now = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        foreach (var batch in keys.Chunk(500))
        {
            var rows = await Task.WhenAll(batch.Select(k => Redis.HashGetAllAsync(k)));
            for (var i = 0; i < batch.Length; i++)
            {
                var aggregate = AggregateContextStats(batch[i][prefix.Length..], rows[i], now);
                if (aggregate != null) stats.Add(aggregate);
            }
        }
        return new { workerId = ShardId, stats };
    }

    internal static object? AggregateContextStats(string contextKey, HashEntry[] entries, long now)
    {
        long requests = 0, successes = 0, totalLatency = 0;
        int weight = 0, severity = 0;
        bool active = false;
        foreach (var entry in entries)
        {
            try
            {
                using var json = JsonDocument.Parse(entry.Value.ToString());
                var shard = json.RootElement;
                if (!shard.TryGetProperty("la", out var lastActive) || now - lastActive.GetInt64() > 120_000) continue;
                long shardRequests = 0, shardSuccesses = 0, shardLatency = 0;
                int shardWeight = shard.TryGetProperty("wt", out var wt) ? wt.GetInt32() : 0;
                int shardSeverity = 0;
                if (shard.TryGetProperty("cb", out var cb) && cb.TryGetProperty("state", out var state))
                    shardSeverity = state.GetString() switch { "open" => 2, "half_open" => 1, _ => 0 };
                if (shard.TryGetProperty("w5", out var window) && window.TryGetProperty("b", out var buckets))
                {
                    foreach (var bucket in buckets.EnumerateArray())
                    {
                        if (now - bucket.GetProperty("ts").GetInt64() >= 300_000) continue;
                        shardRequests += bucket.GetProperty("r").GetInt64();
                        shardSuccesses += bucket.GetProperty("s").GetInt64();
                        shardLatency += bucket.GetProperty("tl").GetInt64();
                    }
                }
                // 坏分片整体跳过，不能把异常前解析的部分桶和状态计入汇总。
                requests += shardRequests;
                successes += shardSuccesses;
                totalLatency += shardLatency;
                weight = Math.Max(weight, shardWeight);
                severity = Math.Max(severity, shardSeverity);
                active = true;
            }
            catch (Exception e) when (e is JsonException or InvalidOperationException or FormatException or KeyNotFoundException)
            { Serilog.Log.ForContext<ProxyService>().Warning(e, "解析代理统计分片失败 {Shard}", entry.Name.ToString()); }
        }
        return active ? new
        {
            contextKey, weight, requests,
            successRate = requests == 0 ? 1d : (double)successes / requests,
            avgLatencyMs = requests == 0 ? 0d : (double)totalLatency / requests,
            circuitState = severity switch { 2 => "open", 1 => "half_open", _ => "closed" },
        } : null;
    }

    // ========== 全局传输配置 ==========

    public async Task<Dictionary<string, object>> GetTransportConfigAsync()
    {
        var tenantId = ProxyTenant.Id;
        var row = await _db.Queryable<BizProxyConfig>().Where(t => t.ConfigKey == TransportConfigKey && t.TenantId == tenantId).FirstAsync();
        return row?.ConfigJson ?? new Dictionary<string, object>();
    }

    // 合并 partial 到 current，去除 null 值后整存。不填默认（默认只在转发引擎 resolve 时套用）。
    public async Task<Dictionary<string, object>> UpdateTransportConfigAsync(ReqUpdateTransportConfig dto)
    {
        await ValidateReferencesAsync(null, dto.TlsFingerprintProfileId);
        var tenantId = ProxyTenant.Id;
        var current = await GetTransportConfigAsync();
        var merged = new Dictionary<string, object>(current);
        void Set(string key, object? val) { if (val != null) merged[key] = val; }
        Set("tcpNoDelay", dto.TcpNoDelay);
        Set("tcpKeepAlive", dto.TcpKeepAlive);
        Set("tcpKeepAliveInitialDelay", dto.TcpKeepAliveInitialDelay);
        Set("connections", dto.Connections);
        Set("pipelining", dto.Pipelining);
        Set("allowH2", dto.AllowH2);
        Set("keepAliveTimeout", dto.KeepAliveTimeout);
        Set("keepAliveMaxTimeout", dto.KeepAliveMaxTimeout);
        Set("headersTimeout", dto.HeadersTimeout);
        Set("bodyTimeout", dto.BodyTimeout);
        Set("socksTimeout", dto.SocksTimeout);
        Set("maxCachedSessions", dto.MaxCachedSessions);
        Set("tlsFingerprintProfileId", dto.TlsFingerprintProfileId);
        Set("socksTlsVerify", dto.SocksTlsVerify);

        var now = TimeUtil.NowUtc;
        var row = await _db.Queryable<BizProxyConfig>().Where(t => t.ConfigKey == TransportConfigKey && t.TenantId == tenantId).FirstAsync();
        if (row != null)
        {
            row.ConfigJson = merged;
            row.UpdateTime = now;
            await _db.Updateable(row).PageSize(1).EnableQueryFilter().ExecuteCommandAsync();
        }
        else
        {
            await _db.Insertable(new BizProxyConfig
            {
                TenantId = tenantId,
                ConfigKey = TransportConfigKey, ConfigValue = "", Description = "传输层配置", ConfigJson = merged,
                CreateTime = now, UpdateTime = now,
            }).ExecuteCommandAsync();
        }
        await PublishConfigChangedAsync();
        return merged;
    }

    // ========== 分组 ==========

    public async Task<List<BizProxyGroup>> FindAllGroupsAsync() =>
        await _db.Queryable<BizProxyGroup>().OrderBy(t => t.Sort).OrderBy(t => t.Id).ToListAsync();

    private async Task SyncGroupToRedisAsync(BizProxyGroup g)
    {
        var cache = new ProxyGroupCache { Id = g.Id, TenantId = g.TenantId, Name = g.Name, Status = g.Status, TransportConfig = g.TransportConfig };
        await Redis.HashSetAsync(ProxyKeys.Groups, g.Id.ToString(), JsonSerializer.Serialize(cache, JsonConfig.Options));
    }

    public async Task<BizProxyGroup> CreateGroupAsync(ReqCreateProxyGroup dto, string operatorName)
    {
        await ValidateReferencesAsync(null, dto.TransportConfig?.TlsFingerprintProfileId);
        var now = TimeUtil.NowUtc;
        var g = new BizProxyGroup
        {
            TenantId = ProxyTenant.Id,
            Name = dto.Name,
            Description = dto.Description,
            Status = dto.Status ?? 1,
            Sort = dto.Sort ?? 0,
            TransportConfig = Sanitize(dto.TransportConfig),
            CreateBy = operatorName, UpdateBy = operatorName, CreateTime = now, UpdateTime = now,
        };
        g.Id = await _db.Insertable(g).ExecuteReturnIdentityAsync();
        await SyncGroupToRedisAsync(g);
        await PublishConfigChangedAsync();
        return g;
    }

    public async Task UpdateGroupAsync(int id, ReqUpdateProxyGroup dto, string operatorName)
    {
        var g = await _db.Queryable<BizProxyGroup>().InSingleAsync(id);
        if (g == null) throw BizErrors.BizError("NOT_FOUND");
        await ValidateReferencesAsync(null, dto.TransportConfig?.TlsFingerprintProfileId);
        if (dto.Name != null) g.Name = dto.Name;
        if (dto.Description != null) g.Description = dto.Description;
        if (dto.Status != null) g.Status = dto.Status.Value;
        if (dto.Sort != null) g.Sort = dto.Sort.Value;
        if (dto.TransportConfig != null) g.TransportConfig = Sanitize(dto.TransportConfig);
        g.UpdateBy = operatorName;
        g.UpdateTime = TimeUtil.NowUtc;
        await _db.Updateable(g).PageSize(1).EnableQueryFilter().ExecuteCommandAsync();
        await SyncGroupToRedisAsync(g);
        await PublishConfigChangedAsync();
    }

    public async Task DeleteGroupAsync(int id) => await WithGroupWriteLockAsync(async () =>
    {
        if (!await _db.Queryable<BizProxyGroup>().Where(t => t.Id == id).AnyAsync()) throw BizErrors.BizError("NOT_FOUND");
        // 受影响代理：删 rel 前先取出，回写它们的 config.groupIds
        var affected = await _db.Queryable<BizProxyGroupRel>().Where(t => t.GroupId == id).Select(t => t.ProxyId).ToListAsync();
        await _db.Deleteable<BizProxyGroupRel>().EnableQueryFilter().Where(t => t.GroupId == id).ExecuteCommandAsync();
        await _db.Deleteable<BizProxyGroup>().EnableQueryFilter().Where(t => t.Id == id).ExecuteCommandAsync();
        await Redis.HashDeleteAsync(ProxyKeys.Groups, id.ToString());
        await Redis.KeyDeleteAsync(ProxyKeys.GroupMembers(id));
        foreach (var pid in affected) await SyncSingleProxyToRedisAsync(pid);
        await PublishConfigChangedAsync();
    });

    public async Task<Dictionary<int, List<int>>> GetProxiesGroupIdsAsync(List<int> proxyIds)
    {
        var map = new Dictionary<int, List<int>>();
        if (proxyIds.Count == 0) return map;
        await RequireProxyIdsAsync(proxyIds);
        var rels = await _db.Queryable<BizProxyGroupRel>().Where(t => proxyIds.Contains(t.ProxyId)).ToListAsync();
        foreach (var rel in rels)
        {
            if (!map.TryGetValue(rel.ProxyId, out var list)) { list = new List<int>(); map[rel.ProxyId] = list; }
            list.Add(rel.GroupId);
        }
        return map;
    }

    public async Task<List<int>> GetProxyGroupIdsAsync(int id)
    {
        await FindByIdAsync(id);
        return await ReadProxyGroupIdsAsync(id);
    }

    // 调用方已读取所属代理时复用，避免缓存同步重复查询父记录。
    internal Task<List<int>> ReadProxyGroupIdsAsync(int id) =>
        _db.Queryable<BizProxyGroupRel>().Where(t => t.ProxyId == id).Select(t => t.GroupId).ToListAsync();

    public async Task SetProxyGroupsAsync(int id, List<int> groupIds) => await WithGroupWriteLockAsync(async () =>
    {
        var oldIds = await GetProxyGroupIdsAsync(id);
        var newIds = groupIds.Distinct().ToList();
        if (newIds.Count > 0)
        {
            var found = await _db.Queryable<BizProxyGroup>().Where(t => newIds.Contains(t.Id)).Select(t => t.Id).ToListAsync();
            var missing = newIds.Except(found).ToList();
            if (missing.Count > 0) throw BizErrors.BizError("NOT_FOUND");
        }
        await _db.Deleteable<BizProxyGroupRel>().EnableQueryFilter().Where(t => t.ProxyId == id).ExecuteCommandAsync();
        if (newIds.Count > 0)
        {
            var now = TimeUtil.NowUtc;
            var rels = newIds.Select(gid => new BizProxyGroupRel { TenantId = ProxyTenant.Id, ProxyId = id, GroupId = gid, CreateTime = now, UpdateTime = now }).ToList();
            await _db.Insertable(rels).ExecuteCommandAsync();
        }
        // group:members 差量更新
        foreach (var gid in oldIds.Except(newIds)) await Redis.SetRemoveAsync(ProxyKeys.GroupMembers(gid), id.ToString());
        foreach (var gid in newIds.Except(oldIds)) await Redis.SetAddAsync(ProxyKeys.GroupMembers(gid), id.ToString());
        await SyncSingleProxyToRedisAsync(id);
        await PublishConfigChangedAsync();
    });
}
