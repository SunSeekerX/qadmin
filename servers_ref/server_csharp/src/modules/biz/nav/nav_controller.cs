using System.Text.Json;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.Biz;

// 导航站后台。权威：server/src/modules_biz/nav/nav.controller.ts（@Controller('nav')）
// biz 模块嵌套契约：分页/详情用 { data = ... } 显式包一层，经响应壳摊平后前端读 res.data.rows / res.data（区别于 system 平铺 rows/total）
// /data 公开聚合直接返回数组，响应壳自动包到 data。GET 仅需登录；增删改/排序带 biz:nav:* 权限（逐字对齐 NestJS）。
[ApiController]
[Route("nav")]
public sealed class NavController : ControllerBase
{
    private readonly NavService _svc;
    public NavController(NavService svc) => _svc = svc;

    // 前端展示的导航数据（公开，免登录）
    [HttpGet("data")]
    [AllowAnonymous]
    public async Task<object> GetNavData() => await _svc.GetFullNavDataAsync();

    // 分页获取分类列表
    [HttpGet("categories")]
    public async Task<object> GetCategoriesPaging([FromQuery] PageQuery query) =>
        new { data = await _svc.GetCategoriesPagingAsync(query) };

    // 分类下网站分页（路径更具体，与 categories/{id} 不冲突——段数不同）
    [HttpGet("categories/{categoryId:int}/websites/paging")]
    public async Task<object> GetWebsitesByCategoryPaging(int categoryId, [FromQuery] PageQuery query) =>
        new { data = await _svc.GetWebsitesByCategoryPagingAsync(categoryId, query) };

    // 分类下网站列表
    [HttpGet("categories/{categoryId:int}/websites")]
    public async Task<object> GetWebsitesByCategory(int categoryId) =>
        await _svc.GetWebsitesByCategoryAsync(categoryId);

    // 分类详情
    [HttpGet("categories/{id:int}")]
    public async Task<object> GetCategoryById(int id) => new { data = await _svc.GetCategoryByIdAsync(id) };

    // 创建分类（返回创建后的实体，对齐 NestJS createCategory 返回 save() 结果 → AjaxResult.success 包到 data）
    [HttpPost("categories")]
    [RequiresPermissions("biz:nav:add")]
    public async Task<object> CreateCategory([FromBody] ReqCreateCategory req) =>
        new { data = await _svc.CreateCategoryAsync(req, HttpContext.UserName()) };

    // 更新分类（返回更新后的实体，对齐 NestJS updateCategory 返回 save() 结果）
    [HttpPut("categories/{id:int}")]
    [RequiresPermissions("biz:nav:edit")]
    public async Task<object> UpdateCategory(int id, [FromBody] ReqUpdateCategory req) =>
        new { data = await _svc.UpdateCategoryAsync(id, req, HttpContext.UserName()) };

    // 删除单个分类（级联删其下网站），对齐 NestJS 返回 { success: true }（响应壳包到 data）
    [HttpDelete("categories/{id:int}")]
    [RequiresPermissions("biz:nav:remove")]
    public async Task<object> DeleteCategory(int id)
    {
        await _svc.DeleteCategoryAsync(id);
        return new { data = new { success = true } };
    }

    // 批量删除分类（body 为 JSON 数组 [1,2]、单个数字 5 或逗号串 "1,2"，前端单删/多删共用此端点），对齐 NestJS 返回 { success: true }
    [HttpDelete("categories")]
    [RequiresPermissions("biz:nav:remove")]
    public async Task<object> BulkDeleteCategories([FromBody] JsonElement ids)
    {
        await _svc.DeleteCategoryByIdsAsync(ParseIds(ids));
        return new { data = new { success = true } };
    }

    // 网站列表
    [HttpGet("websites")]
    public async Task<object> GetWebsites() => await _svc.GetWebsitesAsync();

    // 网站详情
    [HttpGet("websites/{id:int}")]
    public async Task<object> GetWebsiteById(int id) => new { data = await _svc.GetWebsiteByIdAsync(id) };

    // 创建网站（返回创建后的实体，对齐 NestJS createWebsite 返回 save() 结果 → 响应壳包到 data）
    [HttpPost("websites")]
    [RequiresPermissions("biz:nav:add")]
    public async Task<object> CreateWebsite([FromBody] ReqCreateWebsite req) =>
        new { data = await _svc.CreateWebsiteAsync(req, HttpContext.UserName()) };

    // 更新网站（返回更新后的实体，对齐 NestJS updateWebsite 返回 save() 结果）
    [HttpPut("websites/{id:int}")]
    [RequiresPermissions("biz:nav:edit")]
    public async Task<object> UpdateWebsite(int id, [FromBody] ReqUpdateWebsite req) =>
        new { data = await _svc.UpdateWebsiteAsync(id, req, HttpContext.UserName()) };

    // 删除单个网站，对齐 NestJS 返回 { success: true }
    [HttpDelete("websites/{id:int}")]
    [RequiresPermissions("biz:nav:remove")]
    public async Task<object> DeleteWebsite(int id)
    {
        await _svc.DeleteWebsiteByIdAsync(id);
        return new { data = new { success = true } };
    }

    // 批量删除网站（body 同分类批量删，前端单删/多删共用），对齐 NestJS 返回 { success: true }
    [HttpDelete("websites")]
    [RequiresPermissions("biz:nav:remove")]
    public async Task<object> BulkDeleteWebsites([FromBody] JsonElement ids)
    {
        await _svc.DeleteWebsiteByIdsAsync(ParseIds(ids));
        return new { data = new { success = true } };
    }

    // 更新排序（type 为 categories/websites → category/website），对齐 NestJS 返回 { success: true }
    [HttpPut("{type}/{id:int}/sort")]
    [RequiresPermissions("biz:nav:edit")]
    public async Task<object> UpdateSort(string type, int id, [FromBody] ReqUpdateSort req)
    {
        await _svc.UpdateSortAsync(type == "categories" ? "category" : "website", id, req.Sort);
        return new { data = new { success = true } };
    }

    // 检查 URL 是否有效（外呼带 SSRF 防护），对齐 NestJS 返回 { success: bool } → 响应壳包到 data
    [HttpGet("check-url")]
    public async Task<object> CheckUrl([FromQuery] string url) =>
        new { data = new { success = await _svc.CheckUrlAsync(url) } };

    // 获取网站图标（详情返回字符串，响应壳包到 data）
    [HttpGet("favicon")]
    public object GetFavicon([FromQuery] string url) => _svc.GetFavicon(url);

    // body → id 列表：兼容 JSON 数组 [1,2]、单个数字 5、逗号串 "1,2"（前端 row.id||ids.value 两种形态）
    private static List<int> ParseIds(JsonElement ids)
    {
        var list = new List<int>();
        switch (ids.ValueKind)
        {
            case JsonValueKind.Array:
                foreach (var node in ids.EnumerateArray())
                    if (node.ValueKind == JsonValueKind.Number && node.TryGetInt32(out var n)) list.Add(n);
                    else if (node.ValueKind == JsonValueKind.String && int.TryParse(node.GetString(), out var ns)) list.Add(ns);
                break;
            case JsonValueKind.Number:
                if (ids.TryGetInt32(out var single)) list.Add(single);
                break;
            case JsonValueKind.String:
                foreach (var s in (ids.GetString() ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
                    if (int.TryParse(s, out var parsed)) list.Add(parsed);
                break;
        }
        return list;
    }
}
