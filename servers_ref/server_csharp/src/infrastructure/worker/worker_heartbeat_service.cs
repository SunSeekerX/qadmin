using QAdmin.Config;

namespace QAdmin.Infrastructure.Worker;

// 后台心跳：启动注册 → 每 10s 续心跳、每 30s 写快照 → 关停注销。
public sealed class WorkerHeartbeatService : BackgroundService
{
    private readonly WorkerRegistry _registry;
    private readonly ILogger<WorkerHeartbeatService> _logger;

    public WorkerHeartbeatService(WorkerRegistry registry, ILogger<WorkerHeartbeatService> logger)
    {
        _registry = registry;
        _logger = logger;
    }

    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        try
        {
            await _registry.RegisterAsync();
            _logger.LogInformation("Worker 注册完成: {WorkerId}", _registry.WorkerId);
        }
        catch (Exception e) { _logger.LogWarning(e, "Worker 注册失败, 心跳将重试"); }

        var ticks = 0;
        while (!stoppingToken.IsCancellationRequested)
        {
            try { await Task.Delay(TimeSpan.FromSeconds(10), stoppingToken); }
            catch (TaskCanceledException) { break; }

            try
            {
                await _registry.HeartbeatAsync();
                ticks++;
                if (ticks % 3 == 0) await _registry.SnapshotAsync(); // 每 30s 快照
            }
            catch (Exception e) { _logger.LogWarning(e, "Worker 心跳失败"); }
        }
    }

    public override async Task StopAsync(CancellationToken cancellationToken)
    {
        try
        {
            await _registry.DeregisterAsync();
            _logger.LogInformation("Worker 注销完成: {WorkerId}", _registry.WorkerId);
        }
        catch (Exception e) { _logger.LogWarning(e, "Worker 注销失败"); }
        await base.StopAsync(cancellationToken);
    }
}
