using System.Collections.Concurrent;
using System.Diagnostics;
using QAdmin.Config;

namespace QAdmin.Middleware;

// 进程内限流（per method+path+ip，120/60s），对齐 NestJS CustomThrottlerGuard。多实例为每实例独立。dev 跳过。
public sealed class ThrottleMiddleware
{
    private readonly RequestDelegate _next;
    private readonly bool _isDev;
    private const int Limit = 120;
    private const int WindowSec = 60;

    private static readonly ConcurrentDictionary<string, (long windowStart, int count)> Windows = new();

    public ThrottleMiddleware(RequestDelegate next, AppConfig cfg)
    {
        _next = next;
        _isDev = cfg.App.IsDev;
    }

    public async Task Invoke(HttpContext ctx)
    {
        if (_isDev) { await _next(ctx); return; }

        var ip = ClientInfoIp(ctx);
        var key = $"{ctx.Request.Method} {ctx.Request.Path}|{ip}";
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        var entry = Windows.AddOrUpdate(key,
            _ => (now, 1),
            (_, cur) => now - cur.windowStart >= WindowSec ? (now, 1) : (cur.windowStart, cur.count + 1));

        if (entry.count > Limit)
        {
            ctx.Response.StatusCode = 429;
            ctx.Response.ContentType = "application/json; charset=utf-8";
            await ctx.Response.WriteAsync("{\"code\":429,\"msg\":\"请求过于频繁，请稍后重试\"}");
            return;
        }
        await _next(ctx);
    }

    private static string ClientInfoIp(HttpContext ctx)
    {
        var xff = ctx.Request.Headers["X-Forwarded-For"].FirstOrDefault();
        if (!string.IsNullOrEmpty(xff)) return xff.Split(',')[0].Trim();
        return ctx.Connection.RemoteIpAddress?.ToString() ?? "";
    }
}

// 请求访问日志：一行 code|method|path|ip|duration
public sealed class RequestLogMiddleware
{
    private readonly RequestDelegate _next;
    private readonly ILogger<RequestLogMiddleware> _logger;

    public RequestLogMiddleware(RequestDelegate next, ILogger<RequestLogMiddleware> logger)
    {
        _next = next;
        _logger = logger;
    }

    public async Task Invoke(HttpContext ctx)
    {
        var sw = Stopwatch.StartNew();
        try { await _next(ctx); }
        finally
        {
            sw.Stop();
            var code = ctx.Response.StatusCode;
            var line = $"code: {code} | method: {ctx.Request.Method} | path: {ctx.Request.Path} | {sw.ElapsedMilliseconds}ms";
            if (code >= 500) _logger.LogError(line);
            else if (code >= 400) _logger.LogWarning(line);
            else _logger.LogInformation(line);
        }
    }
}
