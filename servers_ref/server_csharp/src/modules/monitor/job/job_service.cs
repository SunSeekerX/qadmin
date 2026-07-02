using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;
using StackExchange.Redis;

namespace QAdmin.Modules.Monitor;

public sealed class ReqJobList : PageQuery
{
    public string? JobName { get; set; }
    public string? JobGroup { get; set; }
    public string? Status { get; set; }
}

public sealed class ReqJobLogList : PageQuery
{
    public string? JobName { get; set; }
    public string? JobGroup { get; set; }
    public string? Status { get; set; }
    public string? BeginTime { get; set; }
    public string? EndTime { get; set; }
}

public sealed class JobService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;
    public JobService(ISqlSugarClient db, IConnectionMultiplexer mux) { _db = db; _mux = mux; }
    private IDatabase Redis => _mux.GetDatabase();

    public async Task<PageResult<Job>> ListAsync(ReqJobList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<Job>()
            .WhereIF(!string.IsNullOrEmpty(req.JobName), j => j.JobName.Contains(req.JobName!))
            .WhereIF(!string.IsNullOrEmpty(req.JobGroup), j => j.JobGroup == req.JobGroup)
            .WhereIF(!string.IsNullOrEmpty(req.Status), j => j.Status == req.Status)
            .OrderBy(j => j.CreateTime)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<Job>(rows, total);
    }

    public async Task<Job?> GetByIdAsync(int jobId) => await _db.Queryable<Job>().InSingleAsync(jobId);

    public async Task CreateAsync(Job job, string op)
    {
        if (!JobHandlers.Has(job.InvokeTarget)) throw new ApiException("调用目标未注册: " + job.InvokeTarget);
        job.CreateBy = job.UpdateBy = op;
        job.CreateTime = job.UpdateTime = TimeUtil.NowUtc;
        await _db.Insertable(job).ExecuteCommandAsync();
    }

    public async Task UpdateAsync(Job job, string op)
    {
        if (!JobHandlers.Has(job.InvokeTarget)) throw new ApiException("调用目标未注册: " + job.InvokeTarget);
        job.UpdateBy = op;
        job.UpdateTime = TimeUtil.NowUtc;
        await _db.Updateable(job).IgnoreColumns(j => new { j.CreateTime, j.CreateBy }).ExecuteCommandAsync();
    }

    public async Task ChangeStatusAsync(int jobId, string status, string op)
    {
        await _db.Updateable<Job>().SetColumns(j => new Job { Status = status, UpdateBy = op, UpdateTime = TimeUtil.NowUtc })
            .Where(j => j.JobId == jobId).ExecuteCommandAsync();
    }

    public async Task DeleteAsync(List<int> jobIds)
        => await _db.Deleteable<Job>().Where(j => jobIds.Contains(j.JobId)).ExecuteCommandAsync();

    public async Task<List<Job>> ListEnabledAsync()
        => await _db.Queryable<Job>().Where(j => j.Status == "0").ToListAsync();

    public async Task<PageResult<JobLog>> JobLogListAsync(ReqJobLogList req)
    {
        RefAsync<int> total = 0;
        var query = _db.Queryable<JobLog>()
            .WhereIF(!string.IsNullOrEmpty(req.JobName), j => j.JobName.Contains(req.JobName!))
            .WhereIF(!string.IsNullOrEmpty(req.JobGroup), j => j.JobGroup == req.JobGroup)
            .WhereIF(!string.IsNullOrEmpty(req.Status), j => j.Status == req.Status)
            .WhereIF(!string.IsNullOrEmpty(req.BeginTime), j => j.CreateTime >= TimeUtil.ParseBizTimeToUtc(req.BeginTime!))
            .WhereIF(!string.IsNullOrEmpty(req.EndTime), j => j.CreateTime <= TimeUtil.BizDateNextDayUtc(req.EndTime!))
            .OrderBy(j => j.CreateTime);
        var rows = await query.ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<JobLog>(rows, total);
    }

    public async Task CleanJobLogAsync()
        => await _db.Deleteable<JobLog>().ExecuteCommandAsync();

    public async Task DeleteJobLogAsync(List<int> jobLogIds)
        => await _db.Deleteable<JobLog>().Where(j => jobLogIds.Contains(j.JobLogId)).ExecuteCommandAsync();

    public async Task<long?> GetLastTickMinuteAsync(int jobId, string lang)
    {
        var raw = await Redis.StringGetAsync(RedisKeys.CronLastTickMinute(lang, jobId));
        return raw.HasValue && long.TryParse(raw.ToString(), out var value) ? value : null;
    }

    public async Task SetLastTickMinuteAsync(int jobId, string lang, long minute)
        => await Redis.StringSetAsync(RedisKeys.CronLastTickMinute(lang, jobId), minute.ToString());

    public async Task WriteLogAsync(Job job, string status, string message, string exceptionInfo)
        => await _db.Insertable(new JobLog
        {
            JobName = job.JobName, JobGroup = job.JobGroup, InvokeTarget = job.InvokeTarget ?? "",
            Status = status, JobMessage = message,
            ExceptionInfo = exceptionInfo.Length > 2000 ? exceptionInfo[..2000] : exceptionInfo,
            CreateTime = DateTime.UtcNow,
        }).ExecuteCommandAsync();

    public async Task<bool> RunOnceAsync(Job job, Func<Job, Task<bool>> runner)
    {
        if (job == null) throw new ApiException("任务不存在");
        if (!JobHandlers.Has(job.InvokeTarget)) throw new ApiException("该任务的 handler 未注册，无法执行");
        return await runner(job);
    }
}
