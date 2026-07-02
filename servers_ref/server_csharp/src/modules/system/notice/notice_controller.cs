using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

// 通知公告（对齐 NestJS NoticeController，路由 system/notice）
[ApiController]
[Route("system/notice")]
public sealed class NoticeController : ControllerBase
{
    private readonly NoticeService _svc;
    public NoticeController(NoticeService svc) => _svc = svc;

    [HttpPost("")]
    [RequiresPermissions("system:notice:add")]
    [RepeatSubmit]
    [Log("通知公告", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] ReqSaveNotice req) { await _svc.AddAsync(req, HttpContext.UserName()); return null; }

    [HttpGet("list")]
    [RequiresPermissions("system:notice:query")]
    public async Task<object> List([FromQuery] ReqNoticeList req) => await _svc.ListAsync(req);

    [HttpGet("{noticeId}")]
    [RequiresPermissions("system:notice:query")]
    public async Task<object> One(int noticeId) => new { data = await _svc.FindByIdAsync(noticeId) };

    [HttpPut("")]
    [RequiresPermissions("system:notice:edit")]
    [RepeatSubmit]
    [Log("通知公告", BusinessType.Update)]
    public async Task<object?> Update([FromBody] ReqSaveNotice req) { await _svc.UpdateAsync(req, HttpContext.UserName()); return null; }

    [HttpDelete("{noticeIds}")]
    [RequiresPermissions("system:notice:remove")]
    [Log("通知公告", BusinessType.Delete)]
    public async Task<object?> Delete(string noticeIds)
    {
        var ids = noticeIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteAsync(ids);
        return null;
    }
}
