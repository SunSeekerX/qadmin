using Microsoft.AspNetCore.Mvc;
using MiniExcelLibs;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Middleware;

namespace QAdmin.Modules.Monitor;

[ApiController]
[Route("monitor/operlog")]
public sealed class OperLogController : ControllerBase
{
    private readonly MonLogService _svc;
    public OperLogController(MonLogService svc) => _svc = svc;

    // 分页查询操作记录
    [HttpGet("list")]
    [RequiresPermissions("monitor:operlog:query")]
    public async Task<object?> List([FromQuery] ReqOperLogList req) => await _svc.OperLogListAsync(req);

    // 清空操作记录
    [HttpDelete("clean")]
    [RequiresPermissions("monitor:operlog:remove")]
    [Log("日志管理", BusinessType.Clean)]
    public async Task<object?> Clean()
    {
        await _svc.CleanOperLogAsync();
        return null;
    }

    // 删除操作日志
    [HttpDelete("{operLogIds}")]
    [RequiresPermissions("monitor:operlog:remove")]
    [Log("日志管理", BusinessType.Delete)]
    public async Task<object?> Delete(string operLogIds)
    {
        var ids = operLogIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteOperLogAsync(ids);
        return null;
    }

    // 导出操作日志：复用分页查询（导出当前页 rows），对齐 NestJS exportOperlog
    [HttpPost("export")]
    [RequiresPermissions("monitor:operlog:export")]
    [Keep]
    [Log("日志管理", BusinessType.Export, SaveResponse = false)]
    public async Task<IActionResult> Export([FromBody] ReqOperLogList req)
    {
        var page = await _svc.OperLogListAsync(req);
        var rows = page.Rows.Select(o => new
        {
            模块标题 = o.Title,
            业务类型 = o.BusinessType,
            方法名称 = o.Method,
            请求方式 = o.RequestMethod,
            操作人员 = o.OperName,
            请求URL = o.OperUrl,
            主机地址 = o.OperIp,
            操作地点 = o.OperLocation,
            操作状态 = o.Status,
            操作时间 = TimeUtil.FormatBizTime(o.OperTime),
        }).ToList();
        using var ms = new MemoryStream();
        await MiniExcel.SaveAsAsync(ms, rows);
        return File(ms.ToArray(), "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "operlog.xlsx");
    }
}
