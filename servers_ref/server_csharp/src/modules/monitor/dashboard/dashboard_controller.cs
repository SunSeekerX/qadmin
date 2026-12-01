using Microsoft.AspNetCore.Mvc;
using QAdmin.Middleware;
using QAdmin.Infrastructure.Jwt;
using QAdmin.Infrastructure.Redis;
using QAdmin.Common;

namespace QAdmin.Modules.Monitor;

// 仪表盘全量数据（单接口聚合），对齐 NestJS GET /monitor/dashboard。
// 返回 server/mysql/redis/clickhouse/process/cluster；逐子系统容错降级——单子系统异常返回 fallback + 打全堆栈，不拖垮整体。
// 经 ResponseWrapFilter 摊平后前端读 res.data.server/mysql/redis/clickhouse/process/cluster（controller 显式包一层 data）。
[ApiController]
[Route("monitor/dashboard")]
public sealed class DashboardController : ControllerBase
{
    private readonly DashboardService _dashboard;
    private readonly ClickHouseService _clickhouse;
    private readonly ILogger<DashboardController> _logger;

    public DashboardController(DashboardService dashboard, ClickHouseService clickhouse, ILogger<DashboardController> logger)
    {
        _dashboard = dashboard;
        _clickhouse = clickhouse;
        _logger = logger;
    }

    [HttpGet]
    [RequiresPermissions("monitor:dashboard:query")]
    public async Task<object> GetAll()
    {
        var server = await SafeAsync(_dashboard.GetServerAsync, new { }, "server");
        var mysql = await SafeAsync(_dashboard.GetMysqlAsync, new { }, "mysql");
        var redis = await SafeAsync(_dashboard.GetRedisAsync, new { info = new { }, commandStats = Array.Empty<object>(), dbSize = 0 }, "redis");
        var process = await SafeAsync(_dashboard.GetProcessAsync, new { }, "process");
        var cluster = await SafeAsync(_dashboard.GetClusterAsync, new { workers = Array.Empty<object>(), metrics = new { }, slots = new { } }, "cluster");
        // ClickHouse 概览：GetOverviewAsync 内部已对 CH 异常吞掉返回 connected:false（对齐 NestJS clickhouse 子系统降级）
        var clickhouse = await SafeAsync(_clickhouse.GetOverviewAsync, DashboardService.ClickHouseFallback(), "clickhouse");

        var aggregated = new
        {
            server,
            mysql,
            redis,
            clickhouse,
            process,
            cluster,
        };
        return new { data = aggregated };
    }

    [HttpGet("worker-stream")]
    [RequiresPermissions("monitor:resource:list")]
    [Keep]
    public async Task WorkerStream([FromServices] WorkerStreamFeed feed, [FromServices] SessionValidator sessions,
        [FromServices] AuthCache auth, CancellationToken cancellationToken)
    {
        var token = Request.Headers.Authorization.ToString()[7..];
        using var subscription = feed.Subscribe();
        Response.ContentType = "text/event-stream";
        Response.Headers.CacheControl = "no-cache, no-transform";
        Response.Headers["X-Accel-Buffering"] = "no";
        string? previous = null;
        try
        {
            await foreach (var payload in subscription.Reader.ReadAllAsync(cancellationToken))
            {
                var claims = await sessions.ValidateAsync(token);
                var permissions = await auth.GetPermissionsAsync(claims.UserId);
                if (!permissions.Contains("*:*:*") && !permissions.Contains("monitor:resource:list")) break;
                using var writeTimeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
                writeTimeout.CancelAfter(TimeSpan.FromSeconds(30));
                await Response.WriteAsync(WorkerStreamFeed.Frame(previous, payload), writeTimeout.Token);
                await Response.Body.FlushAsync(writeTimeout.Token);
                previous = payload;
            }
        }
        catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested) { }
        catch (Exception error)
        {
            _logger.LogWarning(error, "Worker 推送连接已关闭");
            HttpContext.Abort();
        }
    }

    // 单子系统容错：异常返回 fallback 并打全堆栈（_logger.LogError 带异常对象输出完整 stack）
    private async Task<object> SafeAsync(Func<Task<object>> fn, object fallback, string label)
    {
        try { return await fn(); }
        catch (Exception e)
        {
            _logger.LogError(e, "[dashboard] {Label} 采集失败", label);
            return fallback;
        }
    }
}
