using System.Diagnostics;
using System.Text.Json;
using System.Text.Json.Nodes;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Infrastructure.Redis;

namespace QAdmin.Infrastructure.Worker;

// Worker 注册：写入共享 qadmin:workers，让 C# 作为 worker 出现在监控里。
// 契约对齐 Go/Rust（kotlin/py 已验证）：
//   - qadmin:workers Hash：field=workerId，value=JSON{lang,pid,hostname,startedAt}
//   - workerId = "csharp_{hostname}_{pid}"，lang="csharp"
//   - 心跳 qadmin:worker:{id}:heartbeat = "1" PX30000，每 10s 续；存活=心跳 key 在
//   - 快照 qadmin:worker:{id}:snapshot:{process} TTL60s，每 30s
//   - 关停 HDEL + DEL 心跳/快照；读列表时惰性清理掉心跳已失效的僵尸 worker
public sealed class WorkerRegistry
{
    public const string Lang = "csharp";
    public readonly string WorkerId;
    public readonly string Hostname;
    public readonly int Pid;
    public readonly string StartedAt;

    private readonly IConnectionMultiplexer _mux;
    private readonly Process _proc = Process.GetCurrentProcess();
    private readonly Queue<JsonObject> _memoryHistory = new();
    private readonly Queue<JsonObject> _eventLoopHistory = new();
    private readonly Queue<JsonObject> _mysqlPoolHistory = new();
    private DateTime _startedAtUtc = DateTime.UtcNow;
    private long _prevCpuTicks;
    private long _prevCpuAtMs;
    private int _sampleCount;

    private const int MaxSamples = 180;

    public WorkerRegistry(IConnectionMultiplexer mux)
    {
        _mux = mux;
        Hostname = Environment.MachineName;
        Pid = Environment.ProcessId;
        WorkerId = $"{Lang}_{Hostname}_{Pid}";
        StartedAt = _startedAtUtc.ToString("yyyy-MM-ddTHH:mm:ss.fffZ");
        _prevCpuTicks = _proc.TotalProcessorTime.Ticks;
        _prevCpuAtMs = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
    }

    private IDatabase Db => _mux.GetDatabase();

    public async Task RegisterAsync()
    {
        var info = new JsonObject
        {
            ["lang"] = Lang,
            ["pid"] = Pid,
            ["hostname"] = Hostname,
            ["startedAt"] = StartedAt,
        };
        await Db.HashSetAsync(RedisKeys.Workers, WorkerId, info.ToJsonString());
        await HeartbeatAsync();
        await SnapshotAsync();
    }

    public async Task HeartbeatAsync()
    {
        await Db.StringSetAsync(RedisKeys.WorkerHeartbeat(WorkerId), "1", TimeSpan.FromSeconds(RedisKeyTtl.WorkerHeartbeat));
        var info = new JsonObject
        {
            ["lang"] = Lang,
            ["pid"] = Pid,
            ["hostname"] = Hostname,
            ["startedAt"] = StartedAt,
            ["lastHeartbeat"] = DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ss.fffZ"),
        };
        await Db.HashSetAsync(RedisKeys.Workers, WorkerId, info.ToJsonString());
    }

    public async Task SnapshotAsync()
    {
        _proc.Refresh();
        _sampleCount++;
        var now = DateTimeOffset.UtcNow;
        var nowMs = now.ToUnixTimeMilliseconds();
        var cpuTicks = _proc.TotalProcessorTime.Ticks;
        var elapsedMs = Math.Max(1, nowMs - _prevCpuAtMs);
        var cpuPercent = Math.Max(0, (cpuTicks - _prevCpuTicks) / TimeSpan.TicksPerMillisecond / (double)elapsedMs * 100.0);
        _prevCpuTicks = cpuTicks;
        _prevCpuAtMs = nowMs;

        var rss = _proc.WorkingSet64;
        var heapUsed = GC.GetTotalMemory(false);
        var uptimeSeconds = (long)(DateTime.UtcNow - _startedAtUtc).TotalSeconds;
        var handles = _proc.HandleCount;

        Enqueue(_memoryHistory, new JsonObject
        {
            ["timestamp"] = nowMs,
            ["rss"] = rss,
            ["heapUsed"] = heapUsed,
            ["heapTotal"] = heapUsed,
        });
        Enqueue(_eventLoopHistory, new JsonObject
        {
            ["timestamp"] = nowMs,
            ["mean"] = 0,
            ["p50"] = 0,
            ["p99"] = 0,
            ["max"] = 0,
        });
        Enqueue(_mysqlPoolHistory, new JsonObject
        {
            ["timestamp"] = nowMs,
            ["total"] = 0,
            ["free"] = 0,
            ["queued"] = 0,
        });

        var snap = new JsonObject
        {
            ["memory"] = new JsonObject
            {
                ["rss"] = rss,
                ["heapUsed"] = heapUsed,
                ["heapTotal"] = heapUsed,
                ["heapSizeLimit"] = GC.GetGCMemoryInfo().TotalAvailableMemoryBytes > 0 ? GC.GetGCMemoryInfo().TotalAvailableMemoryBytes : heapUsed,
                ["external"] = 0,
                ["arrayBuffers"] = 0,
            },
            ["cpu"] = new JsonObject { ["percent"] = Math.Round(cpuPercent, 2) },
            ["uptime"] = uptimeSeconds,
            ["handles"] = handles,
            ["eventLoop"] = new JsonObject
            {
                ["mean"] = 0,
                ["p50"] = 0,
                ["p99"] = 0,
                ["max"] = 0,
            },
            ["mysql"] = new JsonObject
            {
                ["total"] = 0,
                ["free"] = 0,
                ["queued"] = 0,
                ["limit"] = 0,
            },
            ["mysqlPools"] = new JsonObject
            {
                ["default"] = new JsonObject
                {
                    ["total"] = 0,
                    ["free"] = 0,
                    ["queued"] = 0,
                    ["limit"] = 0,
                },
            },
            ["mysqlServer"] = new JsonObject(),
            ["redis"] = new JsonObject(),
            ["gc"] = new JsonObject
            {
                ["majorCount"] = GC.CollectionCount(2),
                ["minorCount"] = GC.CollectionCount(0) + GC.CollectionCount(1),
                ["lastPauseMs"] = 0,
                ["maxPauseMs"] = 0,
                ["totalPauseMs"] = 0,
            },
        };
        await Db.StringSetAsync(RedisKeys.WorkerSnapshot(WorkerId, "process"), snap.ToJsonString(),
            TimeSpan.FromSeconds(RedisKeyTtl.WorkerSnapshot));
        if (_sampleCount % 3 == 0)
        {
            var trends = new JsonObject
            {
                ["memory"] = new JsonArray(_memoryHistory.Select(item => item.DeepClone()).ToArray()),
                ["eventLoop"] = new JsonArray(_eventLoopHistory.Select(item => item.DeepClone()).ToArray()),
                ["mysqlPool"] = new JsonArray(_mysqlPoolHistory.Select(item => item.DeepClone()).ToArray()),
            };
            await Db.StringSetAsync(RedisKeys.WorkerSnapshot(WorkerId, "trends"), trends.ToJsonString(),
                TimeSpan.FromSeconds(RedisKeyTtl.WorkerSnapshot));
        }
    }

    public async Task DeregisterAsync()
    {
        await Db.HashDeleteAsync(RedisKeys.Workers, WorkerId);
        await Db.KeyDeleteAsync(RedisKeys.WorkerHeartbeat(WorkerId));
        await Db.KeyDeleteAsync(RedisKeys.WorkerSnapshot(WorkerId, "process"));
        await Db.KeyDeleteAsync(RedisKeys.WorkerSnapshot(WorkerId, "trends"));
    }

    // 列出存活 worker（惰性清理僵尸）
    public async Task<List<JsonObject>> ListAsync()
    {
        var entries = await Db.HashGetAllAsync(RedisKeys.Workers);
        var rows = new List<JsonObject>();
        foreach (var e in entries)
        {
            var id = e.Name.ToString();
            var alive = await Db.KeyExistsAsync(RedisKeys.WorkerHeartbeat(id));
            if (!alive)
            {
                await Db.HashDeleteAsync(RedisKeys.Workers, id);
                await Db.KeyDeleteAsync(RedisKeys.WorkerSnapshot(id, "process"));
                await Db.KeyDeleteAsync(RedisKeys.WorkerSnapshot(id, "trends"));
                continue;
            }
            try
            {
                var obj = JsonNode.Parse((string)e.Value!)?.AsObject();
                if (obj != null) { obj["id"] = id; rows.Add(obj); }
            }
            catch { /* 跳过损坏项 */ }
        }
        return rows;
    }

    public async Task<Dictionary<string, JsonNode?>> MetricsAsync(List<JsonObject> workers)
    {
        var metrics = new Dictionary<string, JsonNode?>();
        foreach (var w in workers)
        {
            var id = w["id"]?.ToString() ?? "";
            var snap = await Db.StringGetAsync(RedisKeys.WorkerSnapshot(id, "process"));
            metrics[id] = snap.IsNullOrEmpty ? null : JsonNode.Parse((string)snap!);
        }
        return metrics;
    }

    public async Task<Dictionary<string, JsonNode?>> TrendsAsync(List<JsonObject> workers)
    {
        var trends = new Dictionary<string, JsonNode?>();
        foreach (var w in workers)
        {
            var id = w["id"]?.ToString() ?? "";
            var snap = await Db.StringGetAsync(RedisKeys.WorkerSnapshot(id, "trends"));
            trends[id] = snap.IsNullOrEmpty ? null : JsonNode.Parse((string)snap!);
        }
        return trends;
    }

    private static void Enqueue(Queue<JsonObject> queue, JsonObject value)
    {
        queue.Enqueue(value);
        while (queue.Count > MaxSamples)
        {
            queue.Dequeue();
        }
    }
}
