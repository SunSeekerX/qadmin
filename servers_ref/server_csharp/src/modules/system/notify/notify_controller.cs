using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

// 站内信（对齐 NestJS NotifyController，路由 system/notify）
[ApiController]
[Route("system/notify")]
public sealed class NotifyController : ControllerBase
{
    private readonly NotifyService _svc;
    public NotifyController(NotifyService svc) => _svc = svc;

    // ========== 模板管理 ==========

    [HttpGet("template/list")]
    [RequiresPermissions("system:notify-template:query")]
    public async Task<object> TemplateList([FromQuery] ReqNotifyTemplateList req) => await _svc.TemplateListAsync(req);

    [HttpGet("template/{id}")]
    [RequiresPermissions("system:notify-template:query")]
    public async Task<object> TemplateDetail(int id) => new { data = await _svc.FindTemplateByIdAsync(id) };

    [HttpPost("template")]
    [RequiresPermissions("system:notify-template:add")]
    [Log("站内信模板", BusinessType.Insert)]
    public async Task<object?> AddTemplate([FromBody] ReqAddNotifyTemplate req) { await _svc.AddTemplateAsync(req); return null; }

    [HttpPut("template")]
    [RequiresPermissions("system:notify-template:edit")]
    [Log("站内信模板", BusinessType.Update)]
    public async Task<object?> UpdateTemplate([FromBody] ReqUpdateNotifyTemplate req) { await _svc.UpdateTemplateAsync(req); return null; }

    [HttpDelete("template/{ids}")]
    [RequiresPermissions("system:notify-template:remove")]
    [Log("站内信模板", BusinessType.Delete)]
    public async Task<object?> DeleteTemplate(string ids)
    {
        var idArr = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToArray();
        await _svc.DeleteTemplateAsync(idArr);
        return null;
    }

    [HttpPost("send-test")]
    [RequiresPermissions("system:notify-template:edit")]
    [Log("站内信发送测试", BusinessType.Other)]
    public async Task<object?> SendTest([FromBody] ReqSendNotify req) { await _svc.SendAsync(req.TemplateCode, req.UserId, req.Params); return null; }

    // ========== 我的消息 ==========

    [HttpGet("message/my-list")]
    public async Task<object> MyList([FromQuery] ReqMyMessageList req) => await _svc.MyListAsync((int)HttpContext.UserId(), req);

    [HttpGet("message/unread-count")]
    public async Task<object> UnreadCount() => new { data = await _svc.UnreadCountAsync((int)HttpContext.UserId()) };

    [HttpPut("message/read")]
    public async Task<object?> Read([FromBody] ReqRead req) { await _svc.MarkReadAsync((int)HttpContext.UserId(), req.Ids); return null; }

    [HttpPut("message/read-all")]
    public async Task<object?> ReadAll() { await _svc.MarkAllReadAsync((int)HttpContext.UserId()); return null; }

    // 对齐 NestJS @Delete('message/:ids')：Express 下 message/ 空段匹配 ids=''→ParseArrayPipe 得 []→空删成功。
    // ASP.NET 路由不匹配空段，显式加 message/ 与 message 两条空 ids 路由，避免 404。
    [HttpDelete("message/{ids}")]
    [HttpDelete("message/")]
    [HttpDelete("message")]
    public async Task<object?> DeleteMessage(string? ids)
    {
        var idArr = (ids ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToArray();
        await _svc.DeleteMessageAsync((int)HttpContext.UserId(), idArr);
        return null;
    }
}
