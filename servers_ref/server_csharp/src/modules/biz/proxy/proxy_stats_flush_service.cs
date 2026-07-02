namespace QAdmin.Modules.Biz;

// 代理统计 ClickHouse flush。权威：NestJS proxy_pool.service.ts flushProxyStatsToClickHouse（@Cron */10s）+ drainClickHouseSync。
// 每 10s 取出 buffer 批量落 CH；失败回填（不丢）；重入保护（_flushing）；
// IHostApplicationLifetime 停止时 drain 一次（best-effort，CH 不可用则记堆栈丢弃，不阻塞关停）。
public sealed class ProxyStatsFlushService : BackgroundService
{
    private readonly IServiceProvider _sp;
    private readonly ProxyStatsBuffer _buffer;
    private readonly IHostApplicationLifetime _lifetime;
    private readonly ILogger<ProxyStatsFlushService> _logger;
    private int _flushing;

    public ProxyStatsFlushService(IServiceProvider sp, ProxyStatsBuffer buffer, IHostApplicationLifetime lifetime, ILogger<ProxyStatsFlushService> logger)
    {
        _sp = sp;
        _buffer = buffer;
        _lifetime = lifetime;
        _logger = logger;
    }

    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        // 关停时 drain 一次（同 NestJS onModuleDestroy → drainClickHouseSync）
        _lifetime.ApplicationStopping.Register(() => DrainOnStop().GetAwaiter().GetResult());

        while (!stoppingToken.IsCancellationRequested)
        {
            try { await Task.Delay(TimeSpan.FromSeconds(10), stoppingToken); }
            catch (TaskCanceledException) { break; }
            try { await FlushAsync(); }
            catch (Exception e) { Console.Error.WriteLine(e); }
        }
    }

    // 重入保护：上一轮未完成则跳过（CH 慢时不堆叠）
    private async Task FlushAsync()
    {
        if (Interlocked.CompareExchange(ref _flushing, 1, 0) != 0) return;
        try
        {
            var requestBatch = _buffer.DrainRequestLogs();
            var switchBatch = _buffer.DrainSwitchLogs();
            if (requestBatch.Count == 0 && switchBatch.Count == 0) return;

            using var scope = _sp.CreateScope();
            var ch = scope.ServiceProvider.GetRequiredService<ProxyStatsChService>();

            if (requestBatch.Count > 0)
            {
                try { await ch.InsertRequestLogsAsync(requestBatch); }
                catch (Exception e)
                {
                    Console.Error.WriteLine(e);
                    _logger.LogWarning("代理请求日志 CH flush 失败，回填 {Count} 条", requestBatch.Count);
                    _buffer.RequeueRequestLogs(requestBatch);
                }
            }
            if (switchBatch.Count > 0)
            {
                try { await ch.InsertSwitchLogsAsync(switchBatch); }
                catch (Exception e)
                {
                    Console.Error.WriteLine(e);
                    _logger.LogWarning("切换日志 CH flush 失败，回填 {Count} 条", switchBatch.Count);
                    _buffer.RequeueSwitchLogs(switchBatch);
                }
            }
        }
        finally { Interlocked.Exchange(ref _flushing, 0); }
    }

    // 关停 drain：best-effort 落盘剩余 buffer，CH 不可用则记堆栈丢弃（不回填、不阻塞关停）
    private async Task DrainOnStop()
    {
        var requestBatch = _buffer.DrainRequestLogs();
        var switchBatch = _buffer.DrainSwitchLogs();
        if (requestBatch.Count == 0 && switchBatch.Count == 0) return;
        try
        {
            using var scope = _sp.CreateScope();
            var ch = scope.ServiceProvider.GetRequiredService<ProxyStatsChService>();
            if (requestBatch.Count > 0)
            {
                try { await ch.InsertRequestLogsAsync(requestBatch); }
                catch (Exception e) { Console.Error.WriteLine(e); _logger.LogError("shutdown 请求日志落盘失败 ({Count} 条丢失)", requestBatch.Count); }
            }
            if (switchBatch.Count > 0)
            {
                try { await ch.InsertSwitchLogsAsync(switchBatch); }
                catch (Exception e) { Console.Error.WriteLine(e); _logger.LogError("shutdown 切换日志落盘失败 ({Count} 条丢失)", switchBatch.Count); }
            }
        }
        catch (Exception e) { Console.Error.WriteLine(e); }
    }
}
