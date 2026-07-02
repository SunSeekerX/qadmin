using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.Infra;

// API 访问日志 + 错误日志服务（infra:api-access-log / infra:api-error-log）
// 对齐 NestJS ApiLogService。
public sealed class ApiLogService
{
    private readonly ISqlSugarClient _db;
    public ApiLogService(ISqlSugarClient db) => _db = db;

    // ========== 写入（热路径，调用方 fire-and-forget） ==========

    // 写访问日志
    public Task<int> AddAccessLogAsync(ApiAccessLog log) => _db.Insertable(log).ExecuteCommandAsync();

    // 写错误日志
    public Task<int> AddErrorLogAsync(ApiErrorLog log) => _db.Insertable(log).ExecuteCommandAsync();

    // ========== 查询 ==========

    // 分页查询访问日志：requestUrl(LIKE) + userId(等值) + create_time 时间段；恒按 id DESC
    // 时间段：前端业务时区时间字符串转 UTC 比较；结束时间含当天（<= 次日 0 点），对齐 NestJS Between(bizDateRangeToUtc) 闭区间
    public async Task<PageResult<ApiAccessLog>> AccessListAsync(ReqApiAccessLogList req)
    {
        RefAsync<int> total = 0;
        var beginTime = req.Params?.BeginTime;
        var endTime = req.Params?.EndTime;
        var begin = string.IsNullOrEmpty(beginTime) ? default : TimeUtil.ParseBizTimeToUtc(beginTime);
        var end = string.IsNullOrEmpty(endTime) ? default : TimeUtil.BizDateNextDayUtc(endTime);
        var userId = req.UserId ?? 0;
        var rows = await _db.Queryable<ApiAccessLog>()
            .WhereIF(!string.IsNullOrEmpty(req.RequestUrl), a => a.RequestUrl.Contains(req.RequestUrl!))
            .WhereIF(userId != 0, a => a.UserId == userId)
            .WhereIF(!string.IsNullOrEmpty(beginTime), a => a.CreateTime >= begin)
            .WhereIF(!string.IsNullOrEmpty(endTime), a => a.CreateTime <= end)
            .OrderBy(a => a.Id, OrderByType.Desc)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<ApiAccessLog>(rows, total);
    }

    // 分页查询错误日志：requestUrl(LIKE) + processStatus(等值)；恒按 id DESC
    public async Task<PageResult<ApiErrorLog>> ErrorListAsync(ReqApiErrorLogList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<ApiErrorLog>()
            .WhereIF(!string.IsNullOrEmpty(req.RequestUrl), e => e.RequestUrl.Contains(req.RequestUrl!))
            .WhereIF(!string.IsNullOrEmpty(req.ProcessStatus), e => e.ProcessStatus == req.ProcessStatus)
            .OrderBy(e => e.Id, OrderByType.Desc)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<ApiErrorLog>(rows, total);
    }

    // ========== 修改 / 清理 ==========

    // 更新错误日志处理状态（不存在抛"错误日志不存在"）
    public async Task UpdateErrorProcessAsync(int id, string processStatus)
    {
        var exist = await _db.Queryable<ApiErrorLog>().Where(e => e.Id == id).AnyAsync();
        if (!exist) throw new ApiException("错误日志不存在");
        await _db.Updateable<ApiErrorLog>()
            .SetColumns(e => new ApiErrorLog { ProcessStatus = processStatus })
            .Where(e => e.Id == id)
            .ExecuteCommandAsync();
    }

    // 清空访问日志
    public Task<int> CleanAccessAsync() => _db.Deleteable<ApiAccessLog>().Where(a => true).ExecuteCommandAsync();

    // 删除某时间点之前的访问日志，分批 LIMIT 1000 避免长锁，返回删除条数
    public Task<int> CleanAccessBeforeAsync(DateTime cutoff) => DeleteBeforeAsync("api_access_log", cutoff);

    // 删除某时间点之前的错误日志，分批 LIMIT 1000，返回删除条数
    public Task<int> CleanErrorBeforeAsync(DateTime cutoff) => DeleteBeforeAsync("api_error_log", cutoff);

    // 分批删除过期日志：单批 1000 条，循环到无更多。table 为内部常量表名，非用户输入。
    private async Task<int> DeleteBeforeAsync(string table, DateTime cutoff)
    {
        var total = 0;
        var sql = $"DELETE FROM `{table}` WHERE create_time < @cutoff LIMIT 1000";
        for (; ; )
        {
            var pars = new List<SugarParameter> { new("@cutoff", cutoff) };
            var affected = await _db.Ado.ExecuteCommandAsync(sql, pars);
            total += affected;
            if (affected < 1000) break;
        }
        return total;
    }
}
