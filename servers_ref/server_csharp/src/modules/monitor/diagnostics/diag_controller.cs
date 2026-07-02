using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;

namespace QAdmin.Modules.Monitor;

// AI 诊断接口（对齐 NestJS MonDiagController）：持 diag key 免登录访问。Key 走请求头 X-Diag-Key（不进 URL，避免泄露）。
// 公开通道默认关闭（env MonDiagPublicEnabled=true 才开）：未开时所有端点 404（不暴露存在）；已开但 Key 无效/未配置时 401。
// 限流由全局 ThrottleMiddleware 统一兜底（dev 跳过），不在此重复细粒度配置。
[ApiController]
[Route("monitor/diag")]
public sealed class DiagController : ControllerBase
{
    private readonly DiagnosticsService _diagnostics;

    public DiagController(DiagnosticsService diagnostics) => _diagnostics = diagnostics;

    // 自描述入口：列出全部诊断端点
    [HttpGet("index")]
    [AllowAnonymous]
    public async Task<object> Index([FromHeader(Name = "x-diag-key")] string? key)
    {
        await _diagnostics.AssertDiagKeyAsync(key);
        return new
        {
            service = "qadmin 系统性能诊断接口（C# worker 进程内视角）",
            usage = "所有端点都在请求头带 X-Diag-Key:<诊断Key>。endpoints[].path 是相对本入口(index) URL 的同级端点名，把入口 URL 末段 index 替换成该 path 即为完整地址，勿自行猜测前缀（前缀随部署而变）。多 worker 部署下请求随机落在某个 worker，响应中的 workerId 标识来源，重复请求可覆盖其他 worker",
            endpoints = new object[]
            {
                new { path = "report", desc = "综合诊断报告(JSON)：实时 CPU%、进程指标(内存/GC)、Redis 慢查询。排查问题先看这个" },
                new { path = "cpu-profile?seconds=10&top=30", desc = "CPU 采样(EventPipe，阻塞 seconds 秒后返回)：方法级自身耗时占比+所在模块。seconds 1-60" },
                new { path = "realtime", desc = "1 秒窗口实测：真实 CPU%、内存。" },
            },
        };
    }

    // AI 综合诊断报告
    [HttpGet("report")]
    [AllowAnonymous]
    public async Task<object> Report([FromHeader(Name = "x-diag-key")] string? key)
    {
        await _diagnostics.AssertDiagKeyAsync(key);
        return await _diagnostics.GetAiReportAsync();
    }

    // CPU 采样分析
    [HttpGet("cpu-profile")]
    [AllowAnonymous]
    public async Task<object> CpuProfile([FromHeader(Name = "x-diag-key")] string? key,
        [FromQuery] string? seconds, [FromQuery] string? top, [FromQuery] string? format)
    {
        await _diagnostics.AssertDiagKeyAsync(key);
        var sec = Math.Min(60, Math.Max(1, ParseInt(seconds, 10)));
        var topN = Math.Min(200, Math.Max(1, ParseInt(top, 30)));
        return await _diagnostics.RunCpuProfileAsync(sec, topN, format == "raw");
    }

    // 实时运行指标(1 秒窗口实测)
    [HttpGet("realtime")]
    [AllowAnonymous]
    public async Task<object> Realtime([FromHeader(Name = "x-diag-key")] string? key)
    {
        await _diagnostics.AssertDiagKeyAsync(key);
        return await _diagnostics.GetRealtimeStatsAsync();
    }

    private static int ParseInt(string? s, int fallback) => int.TryParse(s, out var v) && v != 0 ? v : fallback;
}
