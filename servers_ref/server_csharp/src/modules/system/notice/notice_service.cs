using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

// 通知公告（对齐 NestJS NoticeService，表 notice）
public sealed class NoticeService
{
    private readonly ISqlSugarClient _db;

    public NoticeService(ISqlSugarClient db) => _db = db;

    // 分页查询：noticeTitle/createBy 模糊，noticeType 精确，select 6 列（NestJS findAndCount 无显式排序）
    public async Task<PageResult<NoticeListRow>> ListAsync(ReqNoticeList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SysNotice>()
            .WhereIF(!string.IsNullOrEmpty(req.NoticeTitle), n => n.NoticeTitle.Contains(req.NoticeTitle!))
            .WhereIF(!string.IsNullOrEmpty(req.CreateBy), n => n.CreateBy!.Contains(req.CreateBy!))
            .WhereIF(!string.IsNullOrEmpty(req.NoticeType), n => n.NoticeType == req.NoticeType)
            .Select(n => new NoticeListRow
            {
                NoticeId = n.NoticeId, NoticeTitle = n.NoticeTitle, CreateBy = n.CreateBy,
                CreateTime = n.CreateTime, NoticeType = n.NoticeType, Status = n.Status,
            })
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<NoticeListRow>(rows, total);
    }

    // 通过 id 查询，返回完整实体（找不到 null）
    public async Task<SysNotice?> FindByIdAsync(int noticeId) =>
        await _db.Queryable<SysNotice>().InSingleAsync(noticeId);

    // 新增公告（createBy=updateBy=操作人）
    public async Task AddAsync(ReqSaveNotice req, string operatorName)
    {
        var now = TimeUtil.NowUtc;
        await _db.Insertable(new SysNotice
        {
            NoticeTitle = req.NoticeTitle, NoticeType = req.NoticeType, NoticeContent = req.NoticeContent,
            Status = req.Status, Remark = req.Remark, CreateBy = operatorName, UpdateBy = operatorName,
            CreateTime = now, UpdateTime = now,
        }).ExecuteCommandAsync();
    }

    // 编辑公告（仅 updateBy）
    public async Task UpdateAsync(ReqSaveNotice req, string operatorName)
    {
        _ = await FindByIdAsync(req.NoticeId) ?? throw new ApiException("公告不存在或不属于当前租户");
        await _db.Updateable<SysNotice>()
            .SetColumns(n => new SysNotice
            {
                NoticeTitle = req.NoticeTitle, NoticeType = req.NoticeType, NoticeContent = req.NoticeContent,
                Status = req.Status, Remark = req.Remark, UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(n => n.NoticeId == req.NoticeId).ExecuteCommandAsync();
    }

    // 硬删（按 IN 一条 SQL）
    public async Task DeleteAsync(List<int> noticeIds) =>
        await _db.Deleteable<SysNotice>().Where(n => noticeIds.Contains(n.NoticeId)).ExecuteCommandAsync();
}
