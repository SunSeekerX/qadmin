using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

public sealed class PostService
{
    private readonly ISqlSugarClient _db;

    public PostService(ISqlSugarClient db) => _db = db;

    // ===== 查询 =====

    // 分页查询（postCode/postName 模糊，status 精确；post_sort、create_time 升序；列精简对齐 NestJS select）
    public async Task<PageResult<PostListRow>> ListAsync(ReqPostList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SysPost>()
            .WhereIF(!string.IsNullOrEmpty(req.PostCode), p => p.PostCode.Contains(req.PostCode!))
            .WhereIF(!string.IsNullOrEmpty(req.PostName), p => p.PostName.Contains(req.PostName!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), p => p.Status == req.Status)
            .OrderBy(p => p.PostSort)
            .OrderBy(p => p.CreateTime)
            .Select(p => new PostListRow
            {
                PostId = p.PostId,
                PostCode = p.PostCode,
                PostName = p.PostName,
                CreateTime = p.CreateTime,
                PostSort = p.PostSort,
                Status = p.Status,
                CreateBy = p.CreateBy,
                Remark = p.Remark,
            })
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<PostListRow>(rows, total);
    }

    public async Task<SysPost?> FindByIdAsync(int postId) =>
        await _db.Queryable<SysPost>().Where(p => p.PostId == postId).FirstAsync();

    public async Task<SysPost?> FindByCodeAsync(string postCode) =>
        await _db.Queryable<SysPost>().Where(p => p.PostCode == postCode).FirstAsync();

    // 全部岗位（按 post_sort 升序），供 UserController 装配岗位下拉调用
    public async Task<List<SysPost>> ListAllAsync() =>
        await _db.Queryable<SysPost>().OrderBy(p => p.PostSort).ToListAsync();

    // ===== 写操作 =====

    public async Task AddAsync(ReqSavePost req, string operatorName)
    {
        if (await FindByCodeAsync(req.PostCode) != null) throw new ApiException("岗位编码已存在，请更换");
        var now = TimeUtil.NowUtc;
        var post = new SysPost
        {
            PostCode = req.PostCode, PostName = req.PostName, PostSort = req.PostSort,
            Status = req.Status, Remark = req.Remark, CreateBy = operatorName, UpdateBy = operatorName,
            CreateTime = now, UpdateTime = now,
        };
        await _db.Insertable(post).ExecuteCommandAsync();
    }

    public async Task UpdateAsync(ReqSavePost req, string operatorName)
    {
        _ = await FindByIdAsync(req.PostId) ?? throw new ApiException("岗位不存在或不属于当前租户");
        await _db.Updateable<SysPost>()
            .SetColumns(p => new SysPost
            {
                PostCode = req.PostCode, PostName = req.PostName, PostSort = req.PostSort,
                Status = req.Status, Remark = req.Remark, UpdateBy = operatorName, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(p => p.PostId == req.PostId).ExecuteCommandAsync();
    }

    // 硬删，按 IN 一条 SQL
    public async Task DeleteAsync(List<int> postIds) =>
        await _db.Deleteable<SysPost>().Where(p => postIds.Contains(p.PostId)).ExecuteCommandAsync();
}
