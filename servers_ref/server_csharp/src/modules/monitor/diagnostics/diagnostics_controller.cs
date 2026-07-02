using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Infrastructure.Redis;
using QAdmin.Middleware;

namespace QAdmin.Modules.Monitor;

// 性能诊断管理端（JWT + admin 角色），对齐 NestJS MonDiagnosticsController。后台 UI 用。
// AI 走 /monitor/diag/*（独立 diag key 认证），两套通道并存互不影响。
// 控制器级权限 monitor:diagnostics:list；NestJS 每方法另要求 admin 角色，这里用 AuthCache 内联校验（无 RequiresRoles 特性）。
[ApiController]
[Route("monitor/diagnostics")]
[RequiresPermissions("monitor:diagnostics:list")]
public sealed class DiagnosticsController : ControllerBase
{
    private readonly DiagnosticsService _diagnostics;
    private readonly DiagProfileBusService _bus;
    private readonly AuthCache _authCache;

    public DiagnosticsController(DiagnosticsService diagnostics, DiagProfileBusService bus, AuthCache authCache)
    {
        _diagnostics = diagnostics;
        _bus = bus;
        _authCache = authCache;
    }

    // 锁定超管：非 admin 角色拒绝（对齐 NestJS @RequiresRoles('admin')）
    private async Task AssertAdminAsync()
    {
        var roleKeys = await _authCache.GetRoleKeysAsync(HttpContext.UserId());
        if (!roleKeys.Contains("admin")) throw new ApiException("没有权限，请联系管理员授权", 403);
    }

    // CPU 采样分析（阻塞 seconds 秒后返回）；worker 指定采样目标进程
    // 包 { data = } —— ResponseWrapFilter 把普通对象摊平到顶层，但前端读 res.data，需显式嵌套
    [HttpGet("cpu-profile")]
    public async Task<object> CpuProfile([FromQuery] string? seconds, [FromQuery] string? top,
        [FromQuery] string? format, [FromQuery] string? worker)
    {
        await AssertAdminAsync();
        var sec = Math.Min(60, Math.Max(1, ParseInt(seconds, 10)));
        var topN = Math.Min(200, Math.Max(1, ParseInt(top, 30)));
        return new { data = await _bus.DispatchAsync(worker, sec, topN, format == "raw") };
    }

    // 在线 worker 列表（供采样选择目标进程）
    [HttpGet("workers")]
    public async Task<object> Workers()
    {
        await AssertAdminAsync();
        return new { data = await _bus.ListWorkersAsync() };
    }

    // 实时运行指标（1 秒窗口实测 CPU%）。包 { data = } 对齐前端 res.data
    [HttpGet("realtime")]
    public async Task<object> Realtime()
    {
        await AssertAdminAsync();
        return new { data = await _diagnostics.GetRealtimeStatsAsync() };
    }

    // AI 综合诊断报告（与 /monitor/diag/report 同款）。包 { data = } 对齐前端 res.data
    [HttpGet("report")]
    public async Task<object> Report()
    {
        await AssertAdminAsync();
        return new { data = await _diagnostics.GetAiReportAsync() };
    }

    // 获取 AI 诊断 Key（密钥敏感，锁定超管）。前端读 res.data.key
    [HttpGet("diag-key")]
    public async Task<object> DiagKey()
    {
        await AssertAdminAsync();
        return new { data = new { key = await _diagnostics.GetDiagKeyAsync() } };
    }

    // 生成/重置 AI 诊断 Key（密钥敏感，锁定超管）。前端读 res.data.key
    [HttpPost("diag-key/regenerate")]
    public async Task<object> RegenerateDiagKey()
    {
        await AssertAdminAsync();
        return new { data = new { key = await _diagnostics.RegenerateDiagKeyAsync() } };
    }

    private static int ParseInt(string? s, int fallback) => int.TryParse(s, out var v) && v != 0 ? v : fallback;
}
