using System.Text.RegularExpressions;
using SqlSugar;
using QAdmin.Common;

namespace QAdmin.Modules.Biz;

// 导航站后台。权威：NestJS nav.service.ts。物理删，无缓存；删分类级联删其下网站；程序关联无外键。
public sealed class NavService
{
    private readonly ISqlSugarClient _db;
    private readonly IHttpClientFactory _httpFactory;

    public NavService(ISqlSugarClient db, IHttpClientFactory httpFactory)
    {
        _db = db;
        _httpFactory = httpFactory;
    }

    // ========== 分类 ==========

    // 全部分类（sort 升序）
    public async Task<List<BizNavCategory>> GetCategoriesAsync() =>
        await _db.Queryable<BizNavCategory>().OrderBy(t => t.Sort).ToListAsync();

    // 分页分类（sort 升序、createTime 升序）
    public async Task<PageResult<BizNavCategory>> GetCategoriesPagingAsync(PageQuery query)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<BizNavCategory>()
            .OrderBy(t => t.Sort)
            .OrderBy(t => t.CreateTime)
            .ToPageListAsync(query.PageNum, query.PageSize, total);
        return new PageResult<BizNavCategory>(rows, total);
    }

    // 分类详情（不存在抛错）
    public async Task<BizNavCategory> GetCategoryByIdAsync(int id)
    {
        var category = await _db.Queryable<BizNavCategory>().InSingleAsync(id);
        if (category == null) throw new ApiException($"分类ID {id} 不存在");
        return category;
    }

    // 新增分类（sort 缺省 0）
    public async Task<BizNavCategory> CreateCategoryAsync(ReqCreateCategory req, string operatorName)
    {
        var now = TimeUtil.NowUtc;
        var category = new BizNavCategory
        {
            Name = req.Name,
            Sort = req.Sort ?? 0,
            Remark = req.Remark ?? "",
            CreateBy = operatorName,
            UpdateBy = operatorName,
            CreateTime = now,
            UpdateTime = now,
        };
        category.Id = await _db.Insertable(category).ExecuteReturnIdentityAsync();
        return category;
    }

    // 编辑分类（合并非空字段后保存）
    public async Task<BizNavCategory> UpdateCategoryAsync(int id, ReqUpdateCategory req, string operatorName)
    {
        var category = await GetCategoryByIdAsync(id);
        if (req.Name != null) category.Name = req.Name;
        if (req.Sort != null) category.Sort = req.Sort.Value;
        if (req.Remark != null) category.Remark = req.Remark;
        category.UpdateBy = operatorName;
        category.UpdateTime = TimeUtil.NowUtc;
        await _db.Updateable(category).ExecuteCommandAsync();
        return category;
    }

    // 删除分类（级联删其下网站）
    public async Task DeleteCategoryAsync(int id)
    {
        await GetCategoryByIdAsync(id);
        await _db.Deleteable<BizNavWebsite>().Where(t => t.CategoryId == id).ExecuteCommandAsync();
        await _db.Deleteable<BizNavCategory>().Where(t => t.Id == id).ExecuteCommandAsync();
    }

    // 批量删除分类（级联删其下网站，WHERE IN）
    public async Task DeleteCategoryByIdsAsync(List<int> idArr)
    {
        if (idArr.Count == 0) return;
        await _db.Deleteable<BizNavWebsite>().Where(t => idArr.Contains(t.CategoryId)).ExecuteCommandAsync();
        await _db.Deleteable<BizNavCategory>().Where(t => idArr.Contains(t.Id)).ExecuteCommandAsync();
    }

    // ========== 网站 ==========

    // 全部网站（sort 升序）
    public async Task<List<BizNavWebsite>> GetWebsitesAsync() =>
        await _db.Queryable<BizNavWebsite>().OrderBy(t => t.Sort).ToListAsync();

    // 网站详情（不存在抛错）
    public async Task<BizNavWebsite> GetWebsiteByIdAsync(int id)
    {
        var website = await _db.Queryable<BizNavWebsite>().InSingleAsync(id);
        if (website == null) throw new ApiException($"网站ID {id} 不存在");
        return website;
    }

    // 分类下网站（sort 升序）
    public async Task<List<BizNavWebsite>> GetWebsitesByCategoryAsync(int categoryId) =>
        await _db.Queryable<BizNavWebsite>().Where(t => t.CategoryId == categoryId).OrderBy(t => t.Sort).ToListAsync();

    // 分类下网站分页（sort 升序、createTime 升序）
    public async Task<PageResult<BizNavWebsite>> GetWebsitesByCategoryPagingAsync(int categoryId, PageQuery query)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<BizNavWebsite>()
            .Where(t => t.CategoryId == categoryId)
            .OrderBy(t => t.Sort)
            .OrderBy(t => t.CreateTime)
            .ToPageListAsync(query.PageNum, query.PageSize, total);
        return new PageResult<BizNavWebsite>(rows, total);
    }

    // 新增网站（校验分类存在，sort 缺省 0）
    public async Task<BizNavWebsite> CreateWebsiteAsync(ReqCreateWebsite req, string operatorName)
    {
        await GetCategoryByIdAsync(req.CategoryId!.Value);
        var now = TimeUtil.NowUtc;
        var website = new BizNavWebsite
        {
            Name = req.Name,
            Description = req.Description ?? "",
            Url = req.Url,
            Color = req.Color,
            Sort = req.Sort ?? 0,
            CategoryId = req.CategoryId!.Value,
            Remark = req.Remark ?? "",
            CreateBy = operatorName,
            UpdateBy = operatorName,
            CreateTime = now,
            UpdateTime = now,
        };
        website.Id = await _db.Insertable(website).ExecuteReturnIdentityAsync();
        return website;
    }

    // 编辑网站（改分类时校验新分类存在，合并非空字段）
    public async Task<BizNavWebsite> UpdateWebsiteAsync(int id, ReqUpdateWebsite req, string operatorName)
    {
        var website = await GetWebsiteByIdAsync(id);
        if (req.CategoryId != null)
        {
            await GetCategoryByIdAsync(req.CategoryId.Value);
            website.CategoryId = req.CategoryId.Value;
        }
        if (req.Name != null) website.Name = req.Name;
        if (req.Description != null) website.Description = req.Description;
        if (req.Url != null) website.Url = req.Url;
        if (req.Color != null) website.Color = req.Color;
        if (req.Sort != null) website.Sort = req.Sort.Value;
        if (req.Remark != null) website.Remark = req.Remark;
        website.UpdateBy = operatorName;
        website.UpdateTime = TimeUtil.NowUtc;
        await _db.Updateable(website).ExecuteCommandAsync();
        return website;
    }

    // 删除网站（不存在抛错）
    public async Task DeleteWebsiteByIdAsync(int id)
    {
        await GetWebsiteByIdAsync(id);
        await _db.Deleteable<BizNavWebsite>().Where(t => t.Id == id).ExecuteCommandAsync();
    }

    // 批量删除网站（WHERE IN）
    public async Task DeleteWebsiteByIdsAsync(List<int> idArr)
    {
        if (idArr.Count == 0) return;
        await _db.Deleteable<BizNavWebsite>().Where(t => idArr.Contains(t.Id)).ExecuteCommandAsync();
    }

    // 更新排序（type 为 category/website）
    public async Task UpdateSortAsync(string type, int id, int sort)
    {
        var now = TimeUtil.NowUtc;
        if (type == "category")
            await _db.Updateable<BizNavCategory>()
                .SetColumns(t => new BizNavCategory { Sort = sort, UpdateTime = now })
                .Where(t => t.Id == id).ExecuteCommandAsync();
        else
            await _db.Updateable<BizNavWebsite>()
                .SetColumns(t => new BizNavWebsite { Sort = sort, UpdateTime = now })
                .Where(t => t.Id == id).ExecuteCommandAsync();
    }

    // 完整导航数据（分类聚合其下网站，均按 sort 升序，投影字段对齐 NestJS getFullNavData）
    public async Task<List<object>> GetFullNavDataAsync()
    {
        var categories = await GetCategoriesAsync();
        var websites = await GetWebsitesAsync();
        var data = new List<object>();
        foreach (var category in categories.OrderBy(c => c.Sort))
        {
            var items = websites
                .Where(w => w.CategoryId == category.Id)
                .OrderBy(w => w.Sort)
                .Select(w => (object)new
                {
                    id = w.Id,
                    name = w.Name,
                    description = w.Description,
                    url = w.Url,
                    color = w.Color,
                    sort = w.Sort,
                })
                .ToList();
            data.Add(new
            {
                id = category.Id,
                name = category.Name,
                sort = category.Sort,
                items,
            });
        }
        return data;
    }

    // 检查 URL 是否有效（HEAD 请求，对齐 NestJS checkUrl，失败返回 false）
    // SSRF：对齐 NestJS 轻量防护（字面量内网黑名单 + 超时 + 禁 redirect），不做 DNS/IP-pin（决策见 NestJS nav.service.ts 人工决策标记）
    public async Task<bool> CheckUrlAsync(string url)
    {
        try
        {
            if (!Uri.TryCreate(url, UriKind.Absolute, out var uri)) return false;
            if (IsBlockedSsrfHost(uri.Host)) return false;
            // nav_probe 命名客户端：handler 禁自动重定向（防绕过黑名单）；5s 超时
            var http = _httpFactory.CreateClient("nav_probe");
            using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(5));
            using var req = new HttpRequestMessage(HttpMethod.Head, uri);
            var resp = await http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead, cts.Token);
            var code = (int)resp.StatusCode;
            return code >= 200 && code < 300;
        }
        catch (Exception e)
        {
            Serilog.Log.ForContext<NavService>().Warning(e, "URL 检测失败");
            return false;
        }
    }

    // 拦截指向本机/内网/云元数据的 host，防 SSRF（字面量判断，不做 DNS 解析；逐字对齐 NestJS isBlockedSsrfHost）
    private static bool IsBlockedSsrfHost(string hostname)
    {
        var host = Regex.Replace(hostname.ToLowerInvariant(), @"^\[|\]$", "");
        if (host == "localhost" || host == "::1" || host.EndsWith(".local") || host.EndsWith(".internal")) return true;
        var m = Regex.Match(host, @"^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$");
        if (!m.Success) return false;
        var a = int.Parse(m.Groups[1].Value);
        var b = int.Parse(m.Groups[2].Value);
        if (a == 0 || a == 127 || a == 10) return true;
        if (a == 172 && b >= 16 && b <= 31) return true;
        if (a == 192 && b == 168) return true;
        if (a == 169 && b == 254) return true;
        return false;
    }

    // 获取网站图标（Google favicon 服务，对齐 NestJS getFavicon，失败返回空串）
    public string GetFavicon(string url)
    {
        try
        {
            if (!Uri.TryCreate(url, UriKind.Absolute, out var uri)) return "";
            return $"https://www.google.com/s2/favicons?domain={uri.Host}&sz=64";
        }
        catch (Exception e)
        {
            Serilog.Log.ForContext<NavService>().Warning(e, "获取网站图标失败");
            return "";
        }
    }
}
