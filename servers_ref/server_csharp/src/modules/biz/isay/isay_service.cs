using SqlSugar;
using QAdmin.Common;

namespace QAdmin.Modules.Biz;

// 随言（微语）。权威：NestJS isay.service.ts。
public sealed class IsayService
{
    private readonly ISqlSugarClient _db;

    public IsayService(ISqlSugarClient db) => _db = db;

    // 新增（createBy/updateBy 由 controller 注入；时间显式 UTC）
    public async Task AddAsync(ReqIsay req, string operatorName)
    {
        var now = TimeUtil.NowUtc;
        var entity = new BizIsay
        {
            Content = req.Content,
            Status = req.Status,
            CreateBy = operatorName,
            UpdateBy = operatorName,
            CreateTime = now,
            UpdateTime = now,
        };
        await _db.Insertable(entity).ExecuteCommandAsync();
    }

    // 更新（只改 content/status/updateBy/updateTime）
    public async Task UpdateAsync(ReqIsay req, string operatorName)
    {
        await _db.Updateable<BizIsay>()
            .SetColumns(t => new BizIsay
            {
                Content = req.Content,
                Status = req.Status,
                UpdateBy = operatorName,
                UpdateTime = TimeUtil.NowUtc,
            })
            .Where(t => t.Id == req.Id)
            .ExecuteCommandAsync();
    }

    // 后台分页（status 精确，keyword 模糊 content，createTime DESC）
    public async Task<PageResult<BizIsay>> ListAsync(ReqIsayList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<BizIsay>()
            .WhereIF(!string.IsNullOrEmpty(req.Status), t => t.Status == req.Status)
            .WhereIF(!string.IsNullOrEmpty(req.Keyword), t => t.Content.Contains(req.Keyword!))
            .OrderBy(t => t.CreateTime, OrderByType.Desc)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<BizIsay>(rows, total);
    }

    // 公开分页（status 强制 '0'，只返回 id/content/createTime，createTime DESC）
    public async Task<PageResult<object>> PublicListAsync(ReqIsayList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<BizIsay>()
            .Where(t => t.Status == "0")
            .WhereIF(!string.IsNullOrEmpty(req.Keyword), t => t.Content.Contains(req.Keyword!))
            .OrderBy(t => t.CreateTime, OrderByType.Desc)
            .Select(t => new { t.Id, t.Content, t.CreateTime })
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<object>(rows.Cast<object>().ToList(), total);
    }

    public async Task<BizIsay?> GetByIdAsync(int id) =>
        await _db.Queryable<BizIsay>().InSingleAsync(id);

    // 批量删除（WHERE id IN）
    public async Task DeleteByIdsAsync(List<int> idArr)
    {
        if (idArr.Count == 0) return;
        await _db.Deleteable<BizIsay>().Where(t => idArr.Contains(t.Id)).ExecuteCommandAsync();
    }
}
