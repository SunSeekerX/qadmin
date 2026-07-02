using System.Text.Json.Nodes;
using Cronos;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;

namespace QAdmin.Modules.Monitor;

// 资源采集定时任务（对齐 NestJS MonResourceMonitorService 的两个 @Cron）：
// - collectTableSizes：每 6 小时（0 15 */6 * * *，业务时区）SHOW TABLE STATUS → sys_table_size_snapshot，清理 30 天前
// - collectRedisMemory：每小时（0 30 * * * *，业务时区）SCAN 采样 + MEMORY USAGE → top-50 key + 30 前缀聚合，LPUSH 到 qadmin:sys:mem_snapshot（LTRIM 168 条）
// 多后端共库：各自跑本 BackgroundService，抢分布式锁 qadmin:lock:cron:tracker:{name}（对齐 NestJS trackWithLock）保证全局只执行一次。
//
// 接线说明：Program 注册为 HostedService（DistributedLock 已 Singleton，ISqlSugarClient/IConnectionMultiplexer 已注册）：
//   services.AddHostedService<QAdmin.Modules.Monitor.ResourceCollectorService>();
public sealed class ResourceCollectorService : BackgroundService
{
    private readonly IServiceProvider _sp;
    private readonly DistributedLock _lock;
    private readonly IConnectionMultiplexer _mux;
    private readonly AppConfig _cfg;
    private readonly ILogger<ResourceCollectorService> _logger;

    // 对齐 NestJS：表大小每 6 小时 15 分、Redis 内存每小时 30 分（标准 5 段，业务时区判定）
    private static readonly CronExpression TableSizesSchedule = CronExpression.Parse("15 */6 * * *", CronFormat.Standard);
    private static readonly CronExpression RedisMemorySchedule = CronExpression.Parse("30 * * * *", CronFormat.Standard);

    private const string TableSizesLockName = "resource.collectTableSizes";
    private const string RedisMemoryLockName = "resource.collectRedisMemory";
    private const int LockTtlMs = 120_000;

    public ResourceCollectorService(IServiceProvider sp, DistributedLock dlock, IConnectionMultiplexer mux, AppConfig cfg, ILogger<ResourceCollectorService> logger)
    {
        _sp = sp; _lock = dlock; _mux = mux; _cfg = cfg; _logger = logger;
    }

    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        if (_cfg.App.DisableCron)
        {
            _logger.LogInformation("资源采集已禁用 (DisableCron=true)");
            return;
        }
        await Task.WhenAll(
            RunScheduleAsync(TableSizesSchedule, TableSizesLockName, CollectTableSizesAsync, stoppingToken),
            RunScheduleAsync(RedisMemorySchedule, RedisMemoryLockName, CollectRedisMemoryAsync, stoppingToken));
    }

    // 按业务时区算下次触发时刻，到点抢锁后执行（抢不到说明他端已跑）
    private async Task RunScheduleAsync(CronExpression schedule, string lockName, Func<Task> handler, CancellationToken stoppingToken)
    {
        while (!stoppingToken.IsCancellationRequested)
        {
            var now = DateTimeOffset.UtcNow;
            var next = schedule.GetNextOccurrence(now, TimeUtil.BizTz) ?? now.AddHours(1).UtcDateTime;
            var delay = next - now.UtcDateTime;
            if (delay < TimeSpan.Zero) delay = TimeSpan.FromSeconds(1);
            try { await Task.Delay(delay, stoppingToken); }
            catch (TaskCanceledException) { break; }

            try
            {
                await _lock.WithLockAsync($"qadmin:lock:cron:tracker:{lockName}", handler, LockTtlMs);
            }
            catch (Exception e)
            {
                Console.Error.WriteLine(e);
                _logger.LogError("[{LockName}] 采集失败", lockName);
            }
        }
    }

    // ===== 表大小采集 =====
    private async Task CollectTableSizesAsync()
    {
        using var scope = _sp.CreateScope();
        var db = scope.ServiceProvider.GetRequiredService<ISqlSugarClient>();
        var status = await db.Ado.GetDataTableAsync("SHOW TABLE STATUS");
        var now = DateTime.UtcNow;
        var snapshots = new List<SysTableSizeSnapshot>();
        foreach (global::System.Data.DataRow row in status.Rows)
        {
            snapshots.Add(new SysTableSizeSnapshot
            {
                SnapshotAt = now,
                TableName = Convert.ToString(row["Name"]) ?? "",
                TableRows = ToLong(row["Rows"]),
                DataSizeMb = Math.Round(ToLong(row["Data_length"]) / 1024m / 1024m, 2),
                IndexSizeMb = Math.Round(ToLong(row["Index_length"]) / 1024m / 1024m, 2),
            });
        }
        if (snapshots.Count > 0) await db.Insertable(snapshots).ExecuteCommandAsync();
        // 清理 30 天前快照
        await db.Deleteable<SysTableSizeSnapshot>().Where(s => s.SnapshotAt < now.AddDays(-30)).ExecuteCommandAsync();
        _logger.LogDebug("[collectTableSizes] 采集 {Count} 张表大小", snapshots.Count);
    }

    // ===== Redis 内存采集 =====
    private async Task CollectRedisMemoryAsync()
    {
        var db = _mux.GetDatabase();
        var server = _mux.GetServer(_mux.GetEndPoints()[0]);

        var memInfo = await server.InfoAsync("memory");
        long usedMemory = 0;
        string usedMemoryHuman = "0B";
        foreach (var grp in memInfo)
            foreach (var kv in grp)
            {
                if (kv.Key == "used_memory") long.TryParse(kv.Value, out usedMemory);
                else if (kv.Key == "used_memory_human") usedMemoryHuman = kv.Value.Trim();
            }
        var dbSize = await server.DatabaseSizeAsync(_cfg.Redis.Db);

        // SCAN 采样（KeysAsync 底层走 SCAN，禁用 KEYS）+ MEMORY USAGE/TYPE/TTL
        const int sampleSize = 2000;
        const int topN = 50;
        var keySizes = new List<(string key, long bytes, string type, long ttl)>();
        var scanned = 0;
        await foreach (var key in server.KeysAsync(pageSize: 200))
        {
            if (scanned >= sampleSize) break;
            var keyStr = key.ToString();
            long bytes = 0;
            try
            {
                var usage = await db.ExecuteAsync("MEMORY", "USAGE", keyStr);
                if (!usage.IsNull) bytes = (long)usage;
            }
            catch (Exception e) { Console.Error.WriteLine(e); }
            var type = (await db.KeyTypeAsync(key)).ToString().ToLowerInvariant();
            var expiry = await db.KeyTimeToLiveAsync(key);
            var ttl = expiry.HasValue ? (long)expiry.Value.TotalSeconds : -1;
            keySizes.Add((keyStr, bytes, type, ttl));
            scanned++;
        }

        // top-N（按 bytes 降序）
        keySizes.Sort((a, b) => b.bytes.CompareTo(a.bytes));
        var topKeys = new JsonArray();
        foreach (var k in keySizes.Take(topN))
            topKeys.Add(new JsonObject { ["key"] = k.key, ["bytes"] = k.bytes, ["type"] = k.type, ["ttl"] = k.ttl });

        // 按前缀聚合（取前两段 a:b，否则首段），totalBytes 降序取 30
        var prefixMap = new Dictionary<string, (int count, long totalBytes)>();
        foreach (var k in keySizes)
        {
            var parts = k.key.Split(':');
            var prefix = parts.Length >= 2 ? $"{parts[0]}:{parts[1]}" : parts[0];
            var entry = prefixMap.TryGetValue(prefix, out var v) ? v : (0, 0L);
            prefixMap[prefix] = (entry.Item1 + 1, entry.Item2 + k.bytes);
        }
        var prefixStats = new JsonArray();
        foreach (var e in prefixMap.OrderByDescending(e => e.Value.totalBytes).Take(30))
            prefixStats.Add(new JsonObject { ["prefix"] = e.Key, ["count"] = e.Value.count, ["totalBytes"] = e.Value.totalBytes });

        var snapshot = new JsonObject
        {
            ["snapshotAt"] = DateTime.UtcNow.ToString("o"),
            ["totalKeys"] = dbSize,
            ["usedMemory"] = usedMemory,
            ["usedMemoryHuman"] = usedMemoryHuman,
            ["sampledKeys"] = scanned,
            ["topKeys"] = topKeys,
            ["prefixStats"] = prefixStats,
        };

        await db.ListLeftPushAsync(RedisKeys.RedisMemSnapshot, snapshot.ToJsonString());
        await db.ListTrimAsync(RedisKeys.RedisMemSnapshot, 0, RedisKeyLimits.MemSnapshotMax - 1);
        _logger.LogDebug("[collectRedisMemory] 采样 {Scanned} key, top1 bytes={Top1}", scanned, keySizes.Count > 0 ? keySizes[0].bytes : 0);
    }

    private static long ToLong(object? value) => value == null || value == DBNull.Value ? 0 : Convert.ToInt64(value);
}
