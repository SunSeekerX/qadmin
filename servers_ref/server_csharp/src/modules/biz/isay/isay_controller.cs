using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.Biz;

// 随言（微语）。权威：server/src/modules_biz/isay/isay.controller.ts（@Controller('isay')）
// 分页/详情用 { data = ... } 显式包一层，经响应壳摊平后前端读 res.data.rows / res.data（biz 模块契约，区别于 system 平铺 rows/total）
[ApiController]
[Route("isay")]
public sealed class IsayController : ControllerBase
{
    private readonly IsayService _svc;
    public IsayController(IsayService svc) => _svc = svc;

    // 新增
    [HttpPost]
    [RequiresPermissions("biz:isay:add")]
    [RepeatSubmit]
    public async Task<object?> Add([FromBody] ReqIsay req)
    {
        await _svc.AddAsync(req, HttpContext.UserName());
        return null;
    }

    // 公开列表（免登录，status 强制 '0'）
    [HttpGet("public")]
    [AllowAnonymous]
    public async Task<object> PublicList([FromQuery] ReqIsayList req)
    {
        req.Status = "0";
        return new { data = await _svc.PublicListAsync(req) };
    }

    // 后台分页列表
    [HttpGet("list")]
    [RequiresPermissions("biz:isay:query")]
    public async Task<object> List([FromQuery] ReqIsayList req) => new { data = await _svc.ListAsync(req) };

    // 详情
    [HttpGet("{id}")]
    [RequiresPermissions("biz:isay:query")]
    public async Task<object> GetOne(int id) => new { data = await _svc.GetByIdAsync(id) };

    // 更新
    [HttpPut]
    [RequiresPermissions("biz:isay:edit")]
    [RepeatSubmit]
    public async Task<object?> Update([FromBody] ReqIsay req)
    {
        await _svc.UpdateAsync(req, HttpContext.UserName());
        return null;
    }

    // 批量删除（逗号分隔 → WHERE IN）
    [HttpDelete("{ids}")]
    [RequiresPermissions("biz:isay:remove")]
    public async Task<object?> Delete(string ids)
    {
        await _svc.DeleteByIdsAsync(ids.Split(',').Select(int.Parse).ToList());
        return null;
    }
}
