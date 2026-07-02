using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Middleware;
using MiniExcelLibs;

namespace QAdmin.Modules.Monitor;

[ApiController]
[Route("monitor/job")]
public sealed class JobController : ControllerBase
{
    private readonly JobService _svc;
    private readonly JobSchedulerService _scheduler;
    public JobController(JobService svc, JobSchedulerService scheduler) { _svc = svc; _scheduler = scheduler; }

    [HttpGet("list")]
    [RequiresPermissions("monitor:job:query")]
    public async Task<object> List([FromQuery] ReqJobList req) => await _svc.ListAsync(req);

    [HttpGet("{jobId}")]
    [RequiresPermissions("monitor:job:query")]
    public async Task<object> One(int jobId) => new { data = await _svc.GetByIdAsync(jobId) };

    [HttpPost("")]
    [RequiresPermissions("monitor:job:add")]
    [RepeatSubmit]
    [Log("定时任务", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] Job job) { await _svc.CreateAsync(job, HttpContext.UserName()); return null; }

    [HttpPut("")]
    [RequiresPermissions("monitor:job:edit")]
    [RepeatSubmit]
    [Log("定时任务", BusinessType.Update)]
    public async Task<object?> Update([FromBody] Job job) { await _svc.UpdateAsync(job, HttpContext.UserName()); return null; }

    [HttpPut("run")]
    [RequiresPermissions("monitor:job:edit")]
    [RepeatSubmit]
    public async Task<object?> Run([FromBody] ReqRunJob req)
    {
        var job = await _svc.GetByIdAsync(req.JobId);
        var executed = await _svc.RunOnceAsync(job!, _scheduler.RunOnceAsync);
        if (!executed) throw new ApiException("任务仍在运行，已按禁止并发策略跳过");
        return null;
    }

    [HttpPut("changeStatus")]
    [RequiresPermissions("monitor:job:changeStatus")]
    [RepeatSubmit]
    [Log("定时任务", BusinessType.Update)]
    public async Task<object?> ChangeStatus([FromBody] ReqChangeJobStatus req)
    {
        await _svc.ChangeStatusAsync(req.JobId, req.Status, HttpContext.UserName());
        return null;
    }

    [HttpDelete("{jobIds}")]
    [RequiresPermissions("monitor:job:remove")]
    [Log("定时任务", BusinessType.Delete)]
    public async Task<object?> Delete(string jobIds)
    {
        var ids = jobIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteAsync(ids);
        return null;
    }

    [HttpPost("export")]
    [RequiresPermissions("monitor:job:export")]
    [RepeatSubmit]
    [Keep]
    public async Task<IActionResult> Export([FromForm] ReqJobList req)
    {
        var page = await _svc.ListAsync(req);
        var rows = page.Rows.Select(j => new
        {
            任务名称 = j.JobName,
            任务组名 = j.JobGroup,
            调用目标字符串 = j.InvokeTarget,
            cron执行表达式 = j.CronExpression,
            计划执行错误策略 = j.MisfirePolicy == "1" ? "立即执行" : j.MisfirePolicy == "2" ? "执行一次" : "放弃执行",
            状态 = j.Status == "0" ? "正常" : "暂停",
            创建时间 = TimeUtil.FormatBizTime(j.CreateTime),
            创建人 = j.CreateBy,
            备注 = j.Remark,
        }).ToList();
        using var ms = new MemoryStream();
        await MiniExcel.SaveAsAsync(ms, rows);
        return File(ms.ToArray(), "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "job.xlsx");
    }
}

// 定时任务日志：路径 monitor/jobLog（独立控制器，避免 ~/ 绝对路由丢全局 /api-cs 前缀）
[ApiController]
[Route("monitor/jobLog")]
public sealed class JobLogController : ControllerBase
{
    private readonly JobService _svc;
    public JobLogController(JobService svc) => _svc = svc;

    [HttpGet("list")]
    [RequiresPermissions("monitor:job:query")]
    public async Task<object?> JobLogList([FromQuery] ReqJobLogList req, [FromQuery(Name = "params[beginTime]")] string? beginTime, [FromQuery(Name = "params[endTime]")] string? endTime)
    {
        req.BeginTime = beginTime;
        req.EndTime = endTime;
        return await _svc.JobLogListAsync(req);
    }

    [HttpDelete("clean")]
    [RequiresPermissions("monitor:job:remove")]
    public async Task<object?> CleanJobLog()
    {
        await _svc.CleanJobLogAsync();
        return null;
    }

    [HttpDelete("{jobLogIds}")]
    [RequiresPermissions("monitor:job:remove")]
    public async Task<object?> DeleteJobLog(string jobLogIds)
    {
        var ids = jobLogIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteJobLogAsync(ids);
        return null;
    }

    [HttpPost("export")]
    [RequiresPermissions("monitor:job:export")]
    [RepeatSubmit]
    [Keep]
    public async Task<IActionResult> ExportJobLog([FromForm] ReqJobLogList req, [FromForm(Name = "params[beginTime]")] string? beginTime, [FromForm(Name = "params[endTime]")] string? endTime)
    {
        req.BeginTime = beginTime;
        req.EndTime = endTime;
        var page = await _svc.JobLogListAsync(req);
        var rows = page.Rows.Select(l => new
        {
            任务名称 = l.JobName,
            任务组名 = l.JobGroup,
            调用目标字符串 = l.InvokeTarget,
            日志信息 = l.JobMessage,
            执行状态 = l.Status == "0" ? "成功" : "失败",
            异常信息 = l.ExceptionInfo,
            创建时间 = TimeUtil.FormatBizTime(l.CreateTime),
        }).ToList();
        using var ms = new MemoryStream();
        await MiniExcel.SaveAsAsync(ms, rows);
        return File(ms.ToArray(), "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "joblog.xlsx");
    }
}

public sealed class ReqChangeJobStatus
{
    public int JobId { get; set; }
    public string Status { get; set; } = "0";
}

public sealed class ReqRunJob
{
    public int JobId { get; set; }
    public string JobGroup { get; set; } = "";
}
