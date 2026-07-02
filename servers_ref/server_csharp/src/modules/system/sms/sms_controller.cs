using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

// 短信（对齐 NestJS SmsController，路由 system/sms）
[ApiController]
[Route("system/sms")]
public sealed class SmsController : ControllerBase
{
    private readonly SmsService _svc;
    public SmsController(SmsService svc) => _svc = svc;

    // ========== 渠道 ==========

    [HttpGet("channel/list")]
    [RequiresPermissions("system:sms-channel:query")]
    public async Task<object> ChannelList([FromQuery] ReqSmsChannelList req) => await _svc.ChannelListAsync(req);

    [HttpGet("channel/enabled-list")]
    public async Task<object> ChannelEnabledList() => new { data = await _svc.ChannelEnabledListAsync() };

    [HttpGet("channel/{id}")]
    [RequiresPermissions("system:sms-channel:query")]
    public async Task<object> ChannelDetail(int id) => new { data = await _svc.FindChannelByIdAsync(id) };

    [HttpPost("channel")]
    [RequiresPermissions("system:sms-channel:add")]
    [Log("短信渠道", BusinessType.Insert)]
    public async Task<object?> AddChannel([FromBody] ReqAddSmsChannel req) { await _svc.AddChannelAsync(req); return null; }

    [HttpPut("channel")]
    [RequiresPermissions("system:sms-channel:edit")]
    [Log("短信渠道", BusinessType.Update)]
    public async Task<object?> UpdateChannel([FromBody] ReqUpdateSmsChannel req) { await _svc.UpdateChannelAsync(req); return null; }

    [HttpDelete("channel/{ids}")]
    [RequiresPermissions("system:sms-channel:remove")]
    public async Task<object?> DeleteChannel(string ids)
    {
        var idArr = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToArray();
        await _svc.DeleteChannelAsync(idArr);
        return null;
    }

    // ========== 模板 ==========

    [HttpGet("template/list")]
    [RequiresPermissions("system:sms-template:query")]
    public async Task<object> TemplateList([FromQuery] ReqSmsTemplateList req) => await _svc.TemplateListAsync(req);

    [HttpGet("template/{id}")]
    [RequiresPermissions("system:sms-template:query")]
    public async Task<object> TemplateDetail(int id) => new { data = await _svc.FindTemplateByIdAsync(id) };

    [HttpPost("template")]
    [RequiresPermissions("system:sms-template:add")]
    [Log("短信模板", BusinessType.Insert)]
    public async Task<object?> AddTemplate([FromBody] ReqAddSmsTemplate req) { await _svc.AddTemplateAsync(req); return null; }

    [HttpPut("template")]
    [RequiresPermissions("system:sms-template:edit")]
    [Log("短信模板", BusinessType.Update)]
    public async Task<object?> UpdateTemplate([FromBody] ReqUpdateSmsTemplate req) { await _svc.UpdateTemplateAsync(req); return null; }

    [HttpDelete("template/{ids}")]
    [RequiresPermissions("system:sms-template:remove")]
    public async Task<object?> DeleteTemplate(string ids)
    {
        var idArr = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToArray();
        await _svc.DeleteTemplateAsync(idArr);
        return null;
    }

    // ========== 日志 / 发送 ==========

    [HttpGet("log/list")]
    [RequiresPermissions("system:sms-log:query")]
    public async Task<object> LogList([FromQuery] ReqSmsLogList req) => await _svc.LogListAsync(req);

    [HttpPost("send-test")]
    [RequiresPermissions("system:sms-template:edit")]
    [Log("短信发送测试", BusinessType.Other)]
    public async Task<object> SendTest([FromBody] ReqSendSms req) => new { data = await _svc.SendSmsAsync(req.Mobile, req.TemplateCode, req.Params) };
}
