using QAdmin.Config;

namespace QAdmin.Modules.Biz;

// 代理健康检查定时任务。权威：NestJS proxy_health.service.ts @Cron('0 */2 * * * *')（每 2 分钟）。
// 多后端共库：用 TryCheckAllAsync 内的分布式锁（qadmin:proxy:health_check_lock，动态 TTL）做 leader 选举，
// 全局同一窗口只跑一次；本端抢到锁才执行。cronEnabled=false 时跳过。DisableCron 时整体不启动。
public sealed class ProxyHealthCheckService : BackgroundService
{
    private readonly IServiceProvider _sp;
    private readonly AppConfig _cfg;
    private readonly ILogger<ProxyHealthCheckService> _logger;

    public ProxyHealthCheckService(IServiceProvider sp, AppConfig cfg, ILogger<ProxyHealthCheckService> logger)
    {
        _sp = sp;
        _cfg = cfg;
        _logger = logger;
    }

    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        if (_cfg.App.DisableCron)
        {
            _logger.LogInformation("代理健康检查已禁用 (DisableCron=true)");
            return;
        }
        try { await Task.Delay(TimeSpan.FromSeconds(10), stoppingToken); } catch { return; }

        while (!stoppingToken.IsCancellationRequested)
        {
            try { await TickAsync(); }
            catch (Exception e) { _logger.LogError(e, "[proxyHealthCheck] 执行失败"); }
            try { await Task.Delay(TimeSpan.FromMinutes(2), stoppingToken); }
            catch (TaskCanceledException) { break; }
        }
    }

    private async Task TickAsync()
    {
        using var scope = _sp.CreateScope();
        var health = scope.ServiceProvider.GetRequiredService<ProxyHealthService>();
        if (!await health.GetCronEnabledAsync()) return;
        var ran = await health.TryCheckAllAsync("cron");
        if (ran) _logger.LogDebug("[proxyHealthCheck] 完成全量健康检查");
    }
}
