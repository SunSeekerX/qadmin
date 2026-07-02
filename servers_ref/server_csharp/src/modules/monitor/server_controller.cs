using Microsoft.AspNetCore.Mvc;
using QAdmin.Middleware;

namespace QAdmin.Modules.Monitor;

// 服务监控独立端点，对齐 NestJS GET /monitor/server（MonServerController）。
// 返回 { cpu, mem, sys, sysFiles, node }；经 ResponseWrapFilter 摊平后前端读 res.data.cpu/... （controller 显式包一层 data）。
[ApiController]
[Route("monitor")]
public sealed class ServerController : ControllerBase
{
    private readonly MonitorInfoService _info;

    public ServerController(MonitorInfoService info) => _info = info;

    [HttpGet("server")]
    [RequiresPermissions("monitor:server:query")]
    public async Task<object> Data() => new { data = await _info.GetServerInfoAsync() };
}
