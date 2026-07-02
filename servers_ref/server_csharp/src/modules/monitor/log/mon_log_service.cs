using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.Monitor;

// 操作日志列表查询：过滤 title/operName(LIKE) + businessType/status(等值) + oper_time 时间段
public sealed class ReqOperLogList : PageQuery
{
    public string? Title { get; set; }
    public string? OperName { get; set; }
    public string? BusinessType { get; set; }
    public string? Status { get; set; }
    public string? BeginTime { get; set; }
    public string? EndTime { get; set; }
}

// 登录日志列表查询：过滤 ipaddr/userName(LIKE) + status(等值) + login_time 时间段
public sealed class ReqLogininforList : PageQuery
{
    public string? Ipaddr { get; set; }
    public string? UserName { get; set; }
    public string? Status { get; set; }
    public string? BeginTime { get; set; }
    public string? EndTime { get; set; }
}

// 操作日志 + 登录日志服务（monitor:operlog / monitor:logininfor）
public sealed class MonLogService
{
    private readonly ISqlSugarClient _db;
    public MonLogService(ISqlSugarClient db) => _db = db;

    // ========== 操作日志 ==========

    // 分页查询操作日志：对齐 NestJS operLogList
    // 排序：orderByColumn 存在则先按其排（isAsc==='descending'→DESC 否则 ASC），再恒按 operTime DESC
    public async Task<PageResult<OperLog>> OperLogListAsync(ReqOperLogList req)
    {
        RefAsync<int> total = 0;
        var query = _db.Queryable<OperLog>()
            .WhereIF(!string.IsNullOrEmpty(req.Title), o => o.Title.Contains(req.Title!))
            .WhereIF(!string.IsNullOrEmpty(req.OperName), o => o.OperName.Contains(req.OperName!))
            .WhereIF(!string.IsNullOrEmpty(req.BusinessType), o => o.BusinessType == req.BusinessType)
            .WhereIF(!string.IsNullOrEmpty(req.Status), o => o.Status == int.Parse(req.Status!))
            // 时间段：业务时区时间字符串转 UTC 比较；结束时间含当天（<= 次日 0 点），对齐 NestJS Between(bizDateRangeToUtc) 闭区间
            .WhereIF(!string.IsNullOrEmpty(req.BeginTime), o => o.OperTime >= TimeUtil.ParseBizTimeToUtc(req.BeginTime!))
            .WhereIF(!string.IsNullOrEmpty(req.EndTime), o => o.OperTime <= TimeUtil.BizDateNextDayUtc(req.EndTime!));
        if (!string.IsNullOrEmpty(req.OrderByColumn))
        {
            var asc = req.IsAsc == "descending" ? OrderByType.Desc : OrderByType.Asc;
            query = query.OrderBy($"{req.OrderByColumn} {(asc == OrderByType.Desc ? "DESC" : "ASC")}");
        }
        var rows = await query
            .OrderBy(o => o.OperTime, OrderByType.Desc)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<OperLog>(rows, total);
    }

    // 按 ID 列表删除
    public async Task DeleteOperLogAsync(List<int> operLogIds)
        => await _db.Deleteable<OperLog>().Where(o => operLogIds.Contains(o.OperId)).ExecuteCommandAsync();

    // 清空全部
    public async Task CleanOperLogAsync()
        => await _db.Deleteable<OperLog>().Where(o => true).ExecuteCommandAsync();

    // ========== 登录日志 ==========

    // 分页查询登录日志：对齐 NestJS logininforList
    // 排序：仅当 orderByColumn 存在时按其排（isAsc==='descending'→DESC 否则 ASC），否则无显式排序
    public async Task<PageResult<Logininfor>> LogininforListAsync(ReqLogininforList req)
    {
        RefAsync<int> total = 0;
        var query = _db.Queryable<Logininfor>()
            .WhereIF(!string.IsNullOrEmpty(req.Ipaddr), l => l.Ipaddr.Contains(req.Ipaddr!))
            .WhereIF(!string.IsNullOrEmpty(req.UserName), l => l.UserName.Contains(req.UserName!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), l => l.Status == req.Status)
            .WhereIF(!string.IsNullOrEmpty(req.BeginTime), l => l.LoginTime >= TimeUtil.ParseBizTimeToUtc(req.BeginTime!))
            .WhereIF(!string.IsNullOrEmpty(req.EndTime), l => l.LoginTime <= TimeUtil.BizDateNextDayUtc(req.EndTime!));
        if (!string.IsNullOrEmpty(req.OrderByColumn))
        {
            var asc = req.IsAsc == "descending" ? OrderByType.Desc : OrderByType.Asc;
            query = query.OrderBy($"{req.OrderByColumn} {(asc == OrderByType.Desc ? "DESC" : "ASC")}");
        }
        var rows = await query.ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<Logininfor>(rows, total);
    }

    public async Task DeleteLogininforAsync(List<int> infoIds)
        => await _db.Deleteable<Logininfor>().Where(l => infoIds.Contains(l.InfoId)).ExecuteCommandAsync();

    public async Task CleanLogininforAsync()
        => await _db.Deleteable<Logininfor>().Where(l => true).ExecuteCommandAsync();
}
