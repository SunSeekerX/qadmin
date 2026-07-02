using Microsoft.AspNetCore.Mvc;
using MiniExcelLibs;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Middleware;

namespace QAdmin.Modules.Monitor;

[ApiController]
[Route("monitor/logininfor")]
public sealed class LogininforController : ControllerBase
{
    private readonly MonLogService _svc;
    public LogininforController(MonLogService svc) => _svc = svc;

    // 分页查询登录日志
    [HttpGet("list")]
    [RequiresPermissions("monitor:logininfor:query")]
    public async Task<object?> List([FromQuery] ReqLogininforList req) => await _svc.LogininforListAsync(req);

    // 清空登录日志
    [HttpDelete("clean")]
    [RequiresPermissions("monitor:logininfor:remove")]
    [Log("日志记录", BusinessType.Clean)]
    public async Task<object?> Clean()
    {
        await _svc.CleanLogininforAsync();
        return null;
    }

    // 删除登录日志
    [HttpDelete("{logininforIds}")]
    [RequiresPermissions("monitor:logininfor:remove")]
    [Log("日志记录", BusinessType.Delete)]
    public async Task<object?> Delete(string logininforIds)
    {
        var ids = logininforIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteLogininforAsync(ids);
        return null;
    }

    // 导出登录日志：复用分页查询（导出当前页 rows），对齐 NestJS exportLogininfor
    [HttpPost("export")]
    [RequiresPermissions("monitor:logininfor:export")]
    [Keep]
    [Log("日志记录", BusinessType.Export, SaveResponse = false)]
    public async Task<IActionResult> Export([FromBody] ReqLogininforList req)
    {
        var page = await _svc.LogininforListAsync(req);
        var rows = page.Rows.Select(l => new
        {
            用户账号 = l.UserName,
            登录IP地址 = l.Ipaddr,
            登录地点 = l.LoginLocation,
            浏览器类型 = l.Browser,
            浏览器操作系统类型 = l.Os,
            登录状态 = l.Status,
            提示消息 = l.Msg,
            操作时间 = TimeUtil.FormatBizTime(l.LoginTime),
        }).ToList();
        using var ms = new MemoryStream();
        await MiniExcel.SaveAsAsync(ms, rows);
        return File(ms.ToArray(), "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "logininfor.xlsx");
    }
}
