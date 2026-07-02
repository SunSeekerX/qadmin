using System.Text.RegularExpressions;
using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

// 站内信服务（对齐 NestJS NotifyService）：模板管理 + 我的消息 + 按模板发送
public sealed class NotifyService
{
    private readonly ISqlSugarClient _db;
    private readonly QAdmin.Infrastructure.Ws.WebSocketService _ws;

    public NotifyService(ISqlSugarClient db, QAdmin.Infrastructure.Ws.WebSocketService ws)
    {
        _db = db;
        _ws = ws;
    }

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

    // ========== 发送 ==========

    public async Task SendAsync(string code, int userId, Dictionary<string, object>? prms)
    {
        var template = await _db.Queryable<NotifyTemplate>().Where(t => t.Code == code && t.Status == "0").FirstAsync();
        if (template == null) throw new ApiException($"通知模板[{code}]不存在或已停用");
        var now = TimeUtil.NowUtc;
        var content = Render(template.Content, prms);
        await _db.Insertable(new NotifyMessage
        {
            UserId = userId, TemplateId = template.Id, TemplateCode = code, TemplateNickname = template.Nickname,
            TemplateContent = content, TemplateType = template.Type, ReadStatus = "0",
            CreateTime = now, UpdateTime = now,
        }).ExecuteCommandAsync();
        await _ws.SendToUserAsync(userId, "notify", new { content }); // 实时推送（对齐 NestJS appEvents notify）
    }

    public async Task SendBatchAsync(string code, List<int> userIdArr, Dictionary<string, object>? prms)
    {
        var template = await _db.Queryable<NotifyTemplate>().Where(t => t.Code == code && t.Status == "0").FirstAsync();
        if (template == null) throw new ApiException($"通知模板[{code}]不存在或已停用");
        var content = Render(template.Content, prms);
        var now = TimeUtil.NowUtc;
        var messages = userIdArr.Select(userId => new NotifyMessage
        {
            UserId = userId, TemplateId = template.Id, TemplateCode = code, TemplateNickname = template.Nickname,
            TemplateContent = content, TemplateType = template.Type, ReadStatus = "0", CreateTime = now, UpdateTime = now,
        }).ToList();
        if (messages.Count > 0) await _db.Insertable(messages).ExecuteCommandAsync();
        foreach (var userId in userIdArr) await _ws.SendToUserAsync(userId, "notify", new { content });
    }

    // ========== 我的消息 ==========

    public async Task<PageResult<NotifyMessage>> MyListAsync(int userId, ReqMyMessageList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<NotifyMessage>()
            .Where(m => m.UserId == userId)
            .WhereIF(!string.IsNullOrEmpty(req.ReadStatus), m => m.ReadStatus == req.ReadStatus)
            .OrderBy(m => m.Id, OrderByType.Desc)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<NotifyMessage>(rows, total);
    }

    public async Task<int> UnreadCountAsync(int userId) =>
        await _db.Queryable<NotifyMessage>().Where(m => m.UserId == userId && m.ReadStatus == "0").CountAsync();

    public async Task MarkReadAsync(int userId, int[] idArr)
    {
        var now = TimeUtil.NowUtc;
        await _db.Updateable<NotifyMessage>()
            .SetColumns(m => new NotifyMessage { ReadStatus = "1", ReadTime = now, UpdateTime = now })
            .Where(m => idArr.Contains(m.Id) && m.UserId == userId && m.ReadStatus == "0")
            .ExecuteCommandAsync();
    }

    public async Task MarkAllReadAsync(int userId)
    {
        var now = TimeUtil.NowUtc;
        await _db.Updateable<NotifyMessage>()
            .SetColumns(m => new NotifyMessage { ReadStatus = "1", ReadTime = now, UpdateTime = now })
            .Where(m => m.UserId == userId && m.ReadStatus == "0")
            .ExecuteCommandAsync();
    }

    public async Task DeleteMessageAsync(int userId, int[] idArr) =>
        await _db.Deleteable<NotifyMessage>().Where(m => idArr.Contains(m.Id) && m.UserId == userId).ExecuteCommandAsync();

    // ========== 模板管理 ==========

    public async Task AddTemplateAsync(ReqAddNotifyTemplate req)
    {
        if (await _db.Queryable<NotifyTemplate>().AnyAsync(t => t.Code == req.Code)) throw new ApiException("模板编码已存在");
        var now = TimeUtil.NowUtc;
        await _db.Insertable(new NotifyTemplate
        {
            Name = req.Name, Code = req.Code, Nickname = req.Nickname, Content = req.Content,
            Type = req.Type, Status = req.Status, CreateTime = now, UpdateTime = now,
        }).ExecuteCommandAsync();
    }

    public async Task UpdateTemplateAsync(ReqUpdateNotifyTemplate req)
    {
        if (!await _db.Queryable<NotifyTemplate>().AnyAsync(t => t.Id == req.Id)) throw new ApiException("模板不存在");
        await _db.Updateable<NotifyTemplate>()
            .SetColumns(t => new NotifyTemplate
            {
                Name = req.Name, Code = req.Code, Nickname = req.Nickname, Content = req.Content,
                Type = req.Type, Status = req.Status, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(t => t.Id == req.Id).ExecuteCommandAsync();
    }

    public async Task DeleteTemplateAsync(int[] idArr) =>
        await _db.Deleteable<NotifyTemplate>().Where(t => idArr.Contains(t.Id)).ExecuteCommandAsync();

    public async Task<PageResult<NotifyTemplate>> TemplateListAsync(ReqNotifyTemplateList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<NotifyTemplate>()
            .WhereIF(!string.IsNullOrEmpty(req.Name), t => t.Name.Contains(req.Name!))
            .WhereIF(!string.IsNullOrEmpty(req.Code), t => t.Code.Contains(req.Code!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), t => t.Status == req.Status)
            .OrderBy(t => t.CreateTime)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<NotifyTemplate>(rows, total);
    }

    public async Task<NotifyTemplate?> FindTemplateByIdAsync(int id) =>
        await _db.Queryable<NotifyTemplate>().Where(t => t.Id == id).FirstAsync();
}
