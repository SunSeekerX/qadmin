using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.Monitor;

// 在线用户。字节级对齐 NestJS online.controller.ts（@Controller('monitor/online')）。
[ApiController]
[Route("monitor/online")]
public sealed class OnlineController : ControllerBase
{
    private readonly OnlineService _svc;
    public OnlineController(OnlineService svc) => _svc = svc;

    // GET monitor/online/list — 查询在线用户
    [HttpGet("list")]
    [RequiresPermissions("monitor:online:query")]
    public async Task<object> List([FromQuery] string? ipaddr, [FromQuery] string? userName)
        => await _svc.ListAsync(ipaddr, userName);

    // DELETE monitor/online/{tokenKey} — 强退
    [HttpDelete("{tokenKey}")]
    [RequiresPermissions("monitor:online:forceLogout")]
    [Log("强退用户", BusinessType.Force)]
    public async Task<object?> DeletOnline(string tokenKey)
    {
        await _svc.ForceLogoutAsync(tokenKey);
        return null;
    }
}
