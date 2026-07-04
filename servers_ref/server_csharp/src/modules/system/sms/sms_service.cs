using System.Text.Json;
using System.Text.RegularExpressions;
using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

// 短信服务（对齐 NestJS SmsService）：渠道/模板 CRUD + 日志查询 + 按模板发送
public sealed class SmsService
{
    private readonly ISqlSugarClient _db;

    public SmsService(ISqlSugarClient db) => _db = db;

    // 纯函数：模板渲染，{key} 替换为 params[key]，缺失保留占位（对齐 NestJS render）
    private static string Render(string content, Dictionary<string, object>? prms)
    {
        if (prms == null) return content;
        return Regex.Replace(content, @"\{(\w+)\}", m =>
        {
            var key = m.Groups[1].Value;
            return prms.TryGetValue(key, out var v) && v != null ? v.ToString()! : $"{{{key}}}";
        });
    }

    // 按模板编码发短信，落发送日志，返回结果（供登录验证码等业务调用）
    public async Task<SmsSendResult> SendSmsAsync(string mobile, string templateCode, Dictionary<string, object>? prms)
    {
        var template = await _db.Queryable<SmsTemplate>().Where(t => t.Code == templateCode && t.Status == "0").FirstAsync();
        if (template == null) throw new ApiException("短信模板不存在或已停用");
        var channel = await _db.Queryable<SmsChannel>().Where(c => c.Id == template.ChannelId && c.Status == "0").FirstAsync();
        if (channel == null) throw new ApiException("短信渠道不存在或已停用");
        var content = Render(template.Content, prms);
        var log = new SmsLog
        {
            ChannelId = channel.Id,
            TemplateId = template.Id,
            TemplateCode = templateCode,
            Mobile = mobile,
            Content = content,
            Params = prms != null ? JsonSerializer.Serialize(prms) : null,
            CreateTime = TimeUtil.NowUtc,
        };
        SmsSendResult result;
        try
        {
            result = await SmsSenderFactory.Create(channel.Code).SendAsync(channel, mobile, content, template.ApiTemplateId, prms ?? new Dictionary<string, object>());
        }
        catch (Exception e)
        {
            Serilog.Log.ForContext<SmsService>().Error(e, "短信发送失败");
            result = new SmsSendResult { Success = false, Error = e.Message };
        }
        log.SendStatus = result.Success ? "1" : "2";
        var err = result.Error ?? "";
        log.ErrorMsg = err.Length > 512 ? err[..512] : err;
        await _db.Insertable(log).ExecuteCommandAsync();
        return result;
    }

    // ========== 渠道 ==========

    public async Task AddChannelAsync(ReqAddSmsChannel req)
    {
        var now = TimeUtil.NowUtc;
        await _db.Insertable(new SmsChannel
        {
            Signature = req.Signature, Code = req.Code, ApiUrl = req.ApiUrl, ApiKey = req.ApiKey,
            ApiSecret = req.ApiSecret, Status = req.Status, CreateTime = now, UpdateTime = now,
        }).ExecuteCommandAsync();
    }

    public async Task UpdateChannelAsync(ReqUpdateSmsChannel req)
    {
        var exist = await _db.Queryable<SmsChannel>().Where(c => c.Id == req.Id).FirstAsync();
        if (exist == null) throw new ApiException("渠道不存在");
        // 出参打码后编辑回传的可能是打码值(纯 * 串)或留空，此时保持原密钥不覆盖（对齐 NestJS isMaskedOrEmpty）
        var apiKey = IsMaskedOrEmpty(req.ApiKey) ? exist.ApiKey : req.ApiKey;
        var apiSecret = IsMaskedOrEmpty(req.ApiSecret) ? exist.ApiSecret : req.ApiSecret;
        await _db.Updateable<SmsChannel>()
            .SetColumns(c => new SmsChannel
            {
                Signature = req.Signature, Code = req.Code, ApiUrl = req.ApiUrl, ApiKey = apiKey,
                ApiSecret = apiSecret, Status = req.Status, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(c => c.Id == req.Id).ExecuteCommandAsync();
    }

    // 打码或为空判定：留空或纯 * 串视为"不修改"（对齐 NestJS isMaskedOrEmpty）
    private static bool IsMaskedOrEmpty(string? value) => string.IsNullOrEmpty(value) || Regex.IsMatch(value, @"^\*+$");

    public async Task DeleteChannelAsync(int[] idArr) =>
        await _db.Deleteable<SmsChannel>().Where(c => idArr.Contains(c.Id)).ExecuteCommandAsync();

    public async Task<PageResult<SmsChannel>> ChannelListAsync(ReqSmsChannelList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SmsChannel>()
            .WhereIF(!string.IsNullOrEmpty(req.Signature), c => c.Signature.Contains(req.Signature!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), c => c.Status == req.Status)
            .OrderBy(c => c.CreateTime)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<SmsChannel>(rows, total);
    }

    // 启用渠道列表（模板下拉），仅 id/signature/code（对齐 NestJS select）
    public async Task<List<object>> ChannelEnabledListAsync()
    {
        var rows = await _db.Queryable<SmsChannel>()
            .Where(c => c.Status == "0")
            .OrderBy(c => c.CreateTime)
            .Select(c => new { c.Id, c.Signature, c.Code })
            .ToListAsync();
        return rows.Cast<object>().ToList();
    }

    public async Task<SmsChannel?> FindChannelByIdAsync(int id) =>
        await _db.Queryable<SmsChannel>().Where(c => c.Id == id).FirstAsync();

    // ========== 模板 ==========

    public async Task AddTemplateAsync(ReqAddSmsTemplate req)
    {
        if (await _db.Queryable<SmsTemplate>().AnyAsync(t => t.Code == req.Code)) throw new ApiException("模板编码已存在");
        var now = TimeUtil.NowUtc;
        await _db.Insertable(new SmsTemplate
        {
            Code = req.Code, Name = req.Name, Content = req.Content, ApiTemplateId = req.ApiTemplateId,
            ChannelId = req.ChannelId, Status = req.Status, CreateTime = now, UpdateTime = now,
        }).ExecuteCommandAsync();
    }

    public async Task UpdateTemplateAsync(ReqUpdateSmsTemplate req)
    {
        if (!await _db.Queryable<SmsTemplate>().AnyAsync(t => t.Id == req.Id)) throw new ApiException("模板不存在");
        await _db.Updateable<SmsTemplate>()
            .SetColumns(t => new SmsTemplate
            {
                Code = req.Code, Name = req.Name, Content = req.Content, ApiTemplateId = req.ApiTemplateId,
                ChannelId = req.ChannelId, Status = req.Status, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(t => t.Id == req.Id).ExecuteCommandAsync();
    }

    public async Task DeleteTemplateAsync(int[] idArr) =>
        await _db.Deleteable<SmsTemplate>().Where(t => idArr.Contains(t.Id)).ExecuteCommandAsync();

    public async Task<PageResult<SmsTemplate>> TemplateListAsync(ReqSmsTemplateList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SmsTemplate>()
            .WhereIF(!string.IsNullOrEmpty(req.Code), t => t.Code.Contains(req.Code!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), t => t.Status == req.Status)
            .OrderBy(t => t.CreateTime)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<SmsTemplate>(rows, total);
    }

    public async Task<SmsTemplate?> FindTemplateByIdAsync(int id) =>
        await _db.Queryable<SmsTemplate>().Where(t => t.Id == id).FirstAsync();

    // ========== 日志 ==========

    public async Task<PageResult<SmsLog>> LogListAsync(ReqSmsLogList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SmsLog>()
            .WhereIF(!string.IsNullOrEmpty(req.Mobile), l => l.Mobile.Contains(req.Mobile!))
            .WhereIF(!string.IsNullOrEmpty(req.SendStatus), l => l.SendStatus == req.SendStatus)
            .OrderBy(l => l.Id, OrderByType.Desc)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<SmsLog>(rows, total);
    }
}
