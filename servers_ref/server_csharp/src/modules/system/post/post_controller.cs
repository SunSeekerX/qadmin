using Microsoft.AspNetCore.Mvc;
using MiniExcelLibs;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

[ApiController]
[Route("system/post")]
public sealed class PostController : ControllerBase
{
    private readonly PostService _svc;
    public PostController(PostService svc) => _svc = svc;

    [HttpPost("")]
    [RequiresPermissions("system:post:add")]
    [RepeatSubmit]
    [Log("岗位管理", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] ReqSavePost req) { await _svc.AddAsync(req, HttpContext.UserName()); return null; }

    [HttpGet("list")]
    [RequiresPermissions("system:post:query")]
    public async Task<object> List([FromQuery] ReqPostList req) => await _svc.ListAsync(req);

    [HttpGet("{postId}")]
    [RequiresPermissions("system:post:query")]
    public async Task<object> One(int postId) => new { data = await _svc.FindByIdAsync(postId) };

    [HttpPut("")]
    [RequiresPermissions("system:post:edit")]
    [RepeatSubmit]
    [Log("岗位管理", BusinessType.Update)]
    public async Task<object?> Update([FromBody] ReqSavePost req) { await _svc.UpdateAsync(req, HttpContext.UserName()); return null; }

    [HttpDelete("{postIds}")]
    [RequiresPermissions("system:post:remove")]
    [Log("岗位管理", BusinessType.Delete)]
    public async Task<object?> Delete(string postIds)
    {
        var ids = postIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteAsync(ids);
        return null;
    }

    [HttpPost("export")]
    [RequiresPermissions("system:post:export")]
    [RepeatSubmit]
    [Keep]
    [Log("岗位管理", BusinessType.Export, SaveResponse = false)]
    public async Task<IActionResult> Export([FromBody] ReqPostList req)
    {
        var page = await _svc.ListAsync(req);
        var stream = new MemoryStream();
        await stream.SaveAsAsync(page.Rows);
        return File(stream.ToArray(), "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "post.xlsx");
    }
}
