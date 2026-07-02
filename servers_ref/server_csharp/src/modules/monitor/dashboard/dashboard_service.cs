using System.Text.Json.Nodes;
using QAdmin.Infrastructure.Worker;

namespace QAdmin.Modules.Monitor;

// 仪表盘聚合服务：复用现有监控采集（MonitorInfoService 的 server/mysql/redis/process、WorkerRegistry 的 cluster）。
// 不自建采集逻辑，只做编排；ClickHouse 本基座无，固定 fallback。逐子系统容错由 controller 负责。
public sealed class DashboardService
{
    private readonly MonitorInfoService _info;
    private readonly WorkerRegistry _registry;

    public DashboardService(MonitorInfoService info, WorkerRegistry registry)
    {
        _info = info;
        _registry = registry;
    }

    // server: { cpu, mem, sys, sysFiles, node }（对齐 NestJS dashboard.server）
    public Task<object> GetServerAsync() => _info.GetServerInfoAsync();

    // mysql: VERSION/Uptime/连接数/表数等（复用 MonitorInfoService.GetMysqlStatusAsync）
    public Task<object> GetMysqlAsync() => _info.GetMysqlStatusAsync();

    // redis: { info, dbSize, commandStats }（复用 MonitorInfoService.GetRedisInfoAsync，与 cache overview 同源）
    public Task<object> GetRedisAsync() => _info.GetRedisInfoAsync();

    // process: 当前进程实时指标（前端有 worker 在线时优先 cluster，否则回落此）
    public Task<object> GetProcessAsync() => _info.GetDashboardProcess();

    // cluster: { workers, metrics, slots }（复用 WorkerRegistry，与 monitor/worker/metrics 同形）
    public async Task<object> GetClusterAsync()
    {
        var workers = await _registry.ListAsync();
        var metrics = await _registry.MetricsAsync(workers);
        var workerRows = new List<object>(workers.Count);
        foreach (var worker in workers)
        {
            var id = worker["id"]?.ToString() ?? "";
            workerRows.Add(new
            {
                id,
                lang = worker["lang"]?.ToString(),
                pid = worker["pid"]?.GetValue<int?>(),
                hostname = worker["hostname"]?.ToString(),
                startedAt = worker["startedAt"]?.ToString(),
                hasMetrics = metrics.TryGetValue(id, out var metric) && metric is not null,
                hasSlots = false,
            });
        }
        return new { workers = workerRows, metrics, slots = new Dictionary<string, object>() };
    }

    // ClickHouse 固定 fallback：本基座无 CH（对齐 NestJS clickhouse 子系统降级结构）
    public static object ClickHouseFallback() => new
    {
        connected = false,
        version = "",
        database = "",
        uptime = "",
        tableCount = 0,
        totalRows = 0,
        totalBytes = 0,
        topTables = Array.Empty<object>(),
    };
}
