using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

// 邮件（对齐 NestJS MailController，路由 system/mail）
[ApiController]
[Route("system/mail")]
public sealed class MailController : ControllerBase
{
    private readonly MailService _svc;
    public MailController(MailService svc) => _svc = svc;

    // ========== 账号 ==========

    [HttpGet("account/list")]
    [RequiresPermissions("system:mail-account:query")]
    public async Task<object> AccountList([FromQuery] ReqMailAccountList req) => await _svc.AccountListAsync(req);

    [HttpGet("account/enabled-list")]
    public async Task<object> AccountEnabledList() => new { data = await _svc.AccountEnabledListAsync() };

    [HttpGet("account/{id}")]
    [RequiresPermissions("system:mail-account:query")]
    public async Task<object> AccountDetail(int id) => new { data = await _svc.FindAccountByIdAsync(id) };

    [HttpPost("account")]
    [RequiresPermissions("system:mail-account:add")]
    [Log("邮箱账号", BusinessType.Insert)]
    public async Task<object?> AddAccount([FromBody] ReqAddMailAccount req) { await _svc.AddAccountAsync(req); return null; }

    [HttpPut("account")]
    [RequiresPermissions("system:mail-account:edit")]
    [Log("邮箱账号", BusinessType.Update)]
    public async Task<object?> UpdateAccount([FromBody] ReqUpdateMailAccount req) { await _svc.UpdateAccountAsync(req); return null; }

    [HttpDelete("account/{ids}")]
    [RequiresPermissions("system:mail-account:remove")]
    public async Task<object?> DeleteAccount(string ids)
    {
        var idArr = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToArray();
        await _svc.DeleteAccountAsync(idArr);
        return null;
    }

    // ========== 模板 ==========

    [HttpGet("template/list")]
    [RequiresPermissions("system:mail-template:query")]
    public async Task<object> TemplateList([FromQuery] ReqMailTemplateList req) => await _svc.TemplateListAsync(req);

    [HttpGet("template/{id}")]
    [RequiresPermissions("system:mail-template:query")]
    public async Task<object> TemplateDetail(int id) => new { data = await _svc.FindTemplateByIdAsync(id) };

    [HttpPost("template")]
    [RequiresPermissions("system:mail-template:add")]
    [Log("邮件模板", BusinessType.Insert)]
    public async Task<object?> AddTemplate([FromBody] ReqAddMailTemplate req) { await _svc.AddTemplateAsync(req); return null; }

    [HttpPut("template")]
    [RequiresPermissions("system:mail-template:edit")]
    [Log("邮件模板", BusinessType.Update)]
    public async Task<object?> UpdateTemplate([FromBody] ReqUpdateMailTemplate req) { await _svc.UpdateTemplateAsync(req); return null; }

    [HttpDelete("template/{ids}")]
    [RequiresPermissions("system:mail-template:remove")]
    public async Task<object?> DeleteTemplate(string ids)
    {
        var idArr = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToArray();
        await _svc.DeleteTemplateAsync(idArr);
        return null;
    }

    // ========== 日志 / 发送 ==========

    [HttpGet("log/list")]
    [RequiresPermissions("system:mail-log:query")]
    public async Task<object> LogList([FromQuery] ReqMailLogList req) => await _svc.LogListAsync(req);

    [HttpPost("send-test")]
    [RequiresPermissions("system:mail-template:edit")]
    [Log("邮件发送测试", BusinessType.Other)]
    public async Task<object> SendTest([FromBody] ReqSendMail req) => new { data = await _svc.SendAsync(req.To, req.TemplateCode, req.Params) };
}
