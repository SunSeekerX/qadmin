using Cronos;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;
using QAdmin.Modules.System;

namespace QAdmin.Modules.Monitor;

// 定时任务调度执行器（字节级对齐 NestJS JobService.tick 跨后端契约）：
// - 每 60s tick；分钟桶 = floor(unixMs/60000)
// - 到点(isDue, 按 Asia/Shanghai 分钟粒度)的启用任务，按 handler 注册表过滤(未注册跳过)
// - 抢锁 key = qadmin:lock:cron:{jobId}:{分钟桶}，SET NX PX 90000，**不主动释放**靠 TTL 过期 → 多后端同一分钟恰好一次
public sealed class JobSchedulerService : BackgroundService
{
    private const string Lang = "csharp";
    private readonly IServiceProvider _sp;
    private readonly DistributedLock _lock;
    private readonly AppConfig _cfg;
    private readonly ILogger<JobSchedulerService> _logger;
    private static readonly TimeSpan RunLockTtl = TimeSpan.FromHours(1);


    public JobSchedulerService(IServiceProvider sp, DistributedLock dlock, AppConfig cfg, ILogger<JobSchedulerService> logger)
    {
        _sp = sp; _lock = dlock; _cfg = cfg; _logger = logger;
    }

    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        if (_cfg.App.DisableCron)
        {
            _logger.LogInformation("定时任务调度已禁用 (DisableCron=true)");
            return;
        }
        try { await Task.Delay(TimeSpan.FromSeconds(5), stoppingToken); } catch { return; }

        while (!stoppingToken.IsCancellationRequested)
        {
            try { await TickAsync(); }
            catch (Exception e) { _logger.LogError(e, "定时任务 tick 失败"); }
            try { await Task.Delay(TimeSpan.FromSeconds(60), stoppingToken); }
            catch (TaskCanceledException) { break; }
        }
    }

    private async Task TickAsync()
    {
        var nowMs = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        var currentMinute = nowMs / 60000;
        using var scope = _sp.CreateScope();
        var jobService = scope.ServiceProvider.GetRequiredService<JobService>();
        var jobs = await jobService.ListEnabledAsync();

        foreach (var job in jobs)
        {
            var dueBuckets = await DueMinuteBucketsAsync(job.JobId, job.CronExpression, currentMinute, job.MisfirePolicy ?? "3");
            if (dueBuckets.Count == 0) continue;
            if (!JobHandlers.Has(job.InvokeTarget)) continue; // 本端未注册该 handler，交给实现了的后端

            foreach (var bucket in dueBuckets)
            {
                var key = RedisKeys.CronLock(job.JobId, bucket);
                var token = await _lock.TryAcquireAsync(key, 90_000); // SET NX PX90000，不释放
                if (token == null) continue;                          // 已被其它后端抢到
                await RunJobAsync(job);
            }
            await jobService.SetLastTickMinuteAsync(job.JobId, Lang, currentMinute);
        }
    }

    public async Task<bool> RunOnceAsync(Job job)
    {
        if (_cfg.App.DisableCron) throw new ApiException("定时任务已禁用");
        return await RunJobAsync(job);
    }

    private async Task<bool> RunJobAsync(Job job)
    {
        using var scope = _sp.CreateScope();
        var svc = scope.ServiceProvider.GetRequiredService<JobService>();
        var tenantSvc = scope.ServiceProvider.GetRequiredService<TenantService>();
        Func<Task> handler = JobHandlers.Map[job.InvokeTarget!];
        var execute = async () =>
        {
            if (job.TenantScope == "1" && QAdmin.Infrastructure.Tenant.TenantContext.Enabled)
            {
                var tenantIds = await tenantSvc.GetTenantIdListAsync();
                foreach (var tenantId in tenantIds)
                    await QAdmin.Infrastructure.Tenant.TenantContext.RunWithTenantAsync(tenantId, handler);
            }
            else if (job.Concurrent == "0")
            {
                _ = Task.Run(async () =>
                {
                    try { await QAdmin.Infrastructure.Tenant.TenantContext.RunIgnoreAsync(handler); }
                    catch (Exception e) { _logger.LogError(e, "定时任务并发执行失败"); }
                });
            }
            else
            {
                await QAdmin.Infrastructure.Tenant.TenantContext.RunIgnoreAsync(handler);
            }
        };
        try
        {
            if (job.TenantScope == "1" && QAdmin.Infrastructure.Tenant.TenantContext.Enabled)
            {
                await execute();
            }
            else if (job.Concurrent == "1")
            {
                var runLockKey = $"qadmin:lock:cron:running:{job.JobId}";
                var ran = await _lock.WithLockAsync(runLockKey, execute, (int)RunLockTtl.TotalMilliseconds);
                if (!ran) return false;
            }
            else
            {
                await execute();
            }
            await svc.WriteLogAsync(job, "0", "执行成功", "");
            return true;
        }
        catch (Exception e)
        {
            _logger.LogError(e, "定时任务执行失败 jobId={JobId}", job.JobId);
            await svc.WriteLogAsync(job, "1", "执行失败了", e.ToString());
            return true;
        }
    }

    // Quartz 6/7 段去掉秒段取标准 5 段；'?' → '*'（对齐 NestJS normalizeCron）
    private static string NormalizeCron(string expr)
    {
        var parts = expr.Trim().Split(' ', StringSplitOptions.RemoveEmptyEntries);
        var five = parts.Length >= 6 ? parts[1..6] : parts;
        return string.Join(' ', five.Select(p => p == "?" ? "*" : p));
    }

    private static CronExpression? ParseCron(string expr5)
    {
        try { return CronExpression.Parse(expr5, CronFormat.Standard); }
        catch { return null; }
    }

    // 返回本轮应执行的 minute buckets：
    // 3=放弃执行，仅当前分钟；2=执行一次，补最近一个错过窗口；1=立即执行，补最近两个窗口内所有错过分钟
    private async Task<List<long>> DueMinuteBucketsAsync(int jobId, string expr, long currentMinute, string misfirePolicy)
    {
        var expr5 = NormalizeCron(expr);
        using var scope = _sp.CreateScope();
        var jobService = scope.ServiceProvider.GetRequiredService<JobService>();
        var lastTickMinute = await jobService.GetLastTickMinuteAsync(jobId, Lang);
        var startMinute = lastTickMinute.HasValue ? Math.Max(lastTickMinute.Value + 1, 0) : currentMinute;
        var missed = new List<long>();
        for (var bucket = startMinute; bucket < currentMinute; bucket++)
        {
            if (IsDueAt(expr5, bucket * 60000 + 59_999))
            {
                missed.Add(bucket);
            }
        }
        var currentDue = IsDueAt(expr5, currentMinute * 60000 + 59_999);
        if (misfirePolicy == "1") return missed.Concat(currentDue ? new[] { currentMinute } : Array.Empty<long>()).Distinct().ToList();
        if (misfirePolicy == "2") return missed.Count > 0 ? new List<long> { missed[^1] } : (currentDue ? new List<long> { currentMinute } : new List<long>());
        return currentDue ? new List<long> { currentMinute } : new List<long>();
    }

    // 标准 5 段表达式在指定分钟是否到点（业务时区），对齐 NestJS currentDate=本分钟末尾 + prev() 判定
    private static bool IsDueAt(string expr5, long atMs)
    {
        var startOfMinute = atMs - (atMs % 60000);
        var cron = ParseCron(expr5);
        if (cron == null) return false;
        var start = DateTimeOffset.FromUnixTimeMilliseconds(startOfMinute).UtcDateTime;
        var end = DateTimeOffset.FromUnixTimeMilliseconds(startOfMinute + 59_999).UtcDateTime;
        var next = cron.GetNextOccurrence(start, TimeUtil.BizTz, inclusive: true);
        return next.HasValue && next.Value <= end;
    }
}
