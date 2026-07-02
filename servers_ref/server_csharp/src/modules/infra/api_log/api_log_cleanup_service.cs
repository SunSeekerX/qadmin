using Cronos;
using QAdmin.Config;
using QAdmin.Infrastructure.Redis;

namespace QAdmin.Modules.Infra;

// API 日志定时清理（对齐 NestJS ApiLogCleanupJob）。
// 按保留天数删除过期的访问/错误日志，防止表无限增长；
// 多实例（多后端共库）下用分布式锁 RedisKeys.JobLockApiLogCleanup 保证全局只执行一次。
//
// 接线说明：需在 Program 注册为 HostedService（DistributedLock 已是 Singleton，ApiLogService 自动注册为 scoped）：
//   services.AddHostedService<QAdmin.Modules.Infra.ApiLogCleanupService>();
public sealed class ApiLogCleanupService : BackgroundService
{
    private readonly IServiceProvider _sp;
    private readonly DistributedLock _lock;
    private readonly AppConfig _cfg;
    private readonly ILogger<ApiLogCleanupService> _logger;

    // 对齐 NestJS @Cron('0 0 18 * * *')：每天 18:00 UTC（北京 02:00）
    private static readonly CronExpression Schedule = CronExpression.Parse("0 18 * * *", CronFormat.Standard);

    // 保留天数：对齐 NestJS env（访问默认 7 天、错误默认 30 天；设 0 关闭对应清理）
    private static readonly int AccessDays = ParseDays("API_ACCESS_LOG_RETENTION_DAYS", 7);
    private static readonly int ErrorDays = ParseDays("API_ERROR_LOG_RETENTION_DAYS", 30);

    public ApiLogCleanupService(IServiceProvider sp, DistributedLock dlock, AppConfig cfg, ILogger<ApiLogCleanupService> logger)
    {
        _sp = sp; _lock = dlock; _cfg = cfg; _logger = logger;
    }

    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        if (_cfg.App.DisableCron)
        {
            _logger.LogInformation("API 日志清理已禁用 (DisableCron=true)");
            return;
        }

        while (!stoppingToken.IsCancellationRequested)
        {
            var now = DateTime.UtcNow;
            var next = Schedule.GetNextOccurrence(now, TimeZoneInfo.Utc) ?? now.AddDays(1);
            var delay = next - now;
            try { await Task.Delay(delay, stoppingToken); }
            catch (TaskCanceledException) { break; }

            try { await HandleAsync(); }
            catch (Exception e)
            {
                Console.Error.WriteLine(e);
                _logger.LogError("[apiLogCleanup] 清理失败");
            }
        }
    }

    private async Task HandleAsync()
    {
        await _lock.WithLockAsync(RedisKeys.JobLockApiLogCleanup, async () =>
        {
            _logger.LogDebug("[apiLogCleanup] start accessDays={AccessDays} errorDays={ErrorDays}", AccessDays, ErrorDays);
            using var scope = _sp.CreateScope();
            var svc = scope.ServiceProvider.GetRequiredService<ApiLogService>();
            if (AccessDays > 0)
            {
                var deleted = await svc.CleanAccessBeforeAsync(DaysAgo(AccessDays));
                _logger.LogInformation("[apiLogCleanup] access deleted={Deleted}", deleted);
            }
            if (ErrorDays > 0)
            {
                var deleted = await svc.CleanErrorBeforeAsync(DaysAgo(ErrorDays));
                _logger.LogInformation("[apiLogCleanup] error deleted={Deleted}", deleted);
            }
        }, RedisKeyTtl.JobLockApiLogCleanupMs);
    }

    private static int ParseDays(string envName, int fallback)
    {
        var raw = Environment.GetEnvironmentVariable(envName);
        return int.TryParse(raw, out var v) ? v : fallback;
    }

    // 当前时间往前 n 天
    private static DateTime DaysAgo(int days) => DateTime.UtcNow.AddDays(-days);
}
