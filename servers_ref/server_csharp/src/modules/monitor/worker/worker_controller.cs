using Microsoft.AspNetCore.Mvc;
using QAdmin.Infrastructure.Worker;
using QAdmin.Middleware;

namespace QAdmin.Modules.Monitor;

// Worker 监控：读共享 qadmin:workers（含本 C# 实例及任何同 Redis/db 的 worker）
[ApiController]
[Route("monitor/worker")]
public sealed class WorkerController : ControllerBase
{
    private readonly WorkerRegistry _registry;
    public WorkerController(WorkerRegistry registry) => _registry = registry;

    [HttpGet("list")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> List() => new { data = await _registry.ListAsync() };

    [HttpGet("metrics")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> Metrics()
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
        return new { data = new { workers = workerRows, metrics, slots = new Dictionary<string, object>() } };
    }

    [HttpGet("trends")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> Trends()
    {
        var workers = await _registry.ListAsync();
        return new { data = await _registry.TrendsAsync(workers) };
    }
}
