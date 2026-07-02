using System.Text.RegularExpressions;
using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

// 邮件服务（对齐 NestJS MailService）：账号/模板 CRUD + 发送日志 + 按模板发送
public sealed class MailService
{
    private readonly ISqlSugarClient _db;

    public MailService(ISqlSugarClient db) => _db = db;

    // 纯函数：{key} 替换为 params[key]，缺失保留占位（对齐 NestJS render）
    private static string Render(string content, Dictionary<string, object>? prms)
    {
        if (prms == null) return content;
        return Regex.Replace(content, @"\{(\w+)\}", m =>
        {
            var key = m.Groups[1].Value;
            return prms.TryGetValue(key, out var v) && v != null ? v.ToString()! : $"{{{key}}}";
        });
    }

    // 按模板编码发邮件，落发送日志，返回结果（对齐 NestJS send）
    public async Task<MailSendResult> SendAsync(string to, string templateCode, Dictionary<string, object>? prms)
    {
        var template = await _db.Queryable<MailTemplate>().Where(t => t.Code == templateCode && t.Status == "0").FirstAsync();
        if (template == null) throw new ApiException("邮件模板不存在或已停用");
        var account = await _db.Queryable<MailAccount>().Where(a => a.Id == template.AccountId && a.Status == "0").FirstAsync();
        if (account == null) throw new ApiException("邮箱账号不存在或已停用");
        var title = Render(template.Title, prms);
        var content = Render(template.Content, prms);
        var result = await MailSender.SendAsync(account, to, title, content, template.Nickname);
        var errorMsg = result.Error ?? "";
        await _db.Insertable(new MailLog
        {
            AccountId = account.Id,
            TemplateId = template.Id,
            TemplateCode = templateCode,
            ToMail = to,
            Title = title,
            Content = content,
            SendStatus = result.Success ? "1" : "2",
            ErrorMsg = errorMsg.Length > 512 ? errorMsg[..512] : errorMsg,
            CreateTime = TimeUtil.NowUtc,
        }).ExecuteCommandAsync();
        return result;
    }

    // ========== 账号 ==========

    public async Task AddAccountAsync(ReqAddMailAccount req)
    {
        var now = TimeUtil.NowUtc;
        await _db.Insertable(new MailAccount
        {
            Name = req.Name, Mail = req.Mail, Username = req.Username, Password = req.Password,
            Host = req.Host, Port = req.Port, Ssl = req.Ssl, Status = req.Status,
            CreateTime = now, UpdateTime = now,
        }).ExecuteCommandAsync();
    }

    public async Task UpdateAccountAsync(ReqUpdateMailAccount req)
    {
        var exist = await _db.Queryable<MailAccount>().Where(a => a.Id == req.Id).FirstAsync();
        if (exist == null) throw new ApiException("账号不存在");
        // 出参打码后编辑回传的可能是打码值(纯 * 串)或留空，此时保持原密码不覆盖（对齐 NestJS isMaskedOrEmpty）
        var password = IsMaskedOrEmpty(req.Password) ? exist.Password : req.Password;
        await _db.Updateable<MailAccount>()
            .SetColumns(a => new MailAccount
            {
                Name = req.Name, Mail = req.Mail, Username = req.Username, Password = password,
                Host = req.Host, Port = req.Port, Ssl = req.Ssl, Status = req.Status, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(a => a.Id == req.Id).ExecuteCommandAsync();
    }

    // 打码或为空判定：留空或纯 * 串视为"不修改"（对齐 NestJS isMaskedOrEmpty）
    private static bool IsMaskedOrEmpty(string? value) => string.IsNullOrEmpty(value) || Regex.IsMatch(value, @"^\*+$");

    public async Task DeleteAccountAsync(int[] idArr) =>
        await _db.Deleteable<MailAccount>().Where(a => idArr.Contains(a.Id)).ExecuteCommandAsync();

    public async Task<PageResult<MailAccount>> AccountListAsync(ReqMailAccountList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<MailAccount>()
            .WhereIF(!string.IsNullOrEmpty(req.Mail), a => a.Mail.Contains(req.Mail!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), a => a.Status == req.Status)
            .OrderBy(a => a.CreateTime)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<MailAccount>(rows, total);
    }

    // 启用账号列表（模板下拉，只取 id/name/mail，对齐 NestJS accountEnabledList）
    public async Task<List<MailAccount>> AccountEnabledListAsync() =>
        await _db.Queryable<MailAccount>()
            .Where(a => a.Status == "0")
            .OrderBy(a => a.CreateTime)
            .Select(a => new MailAccount { Id = a.Id, Name = a.Name, Mail = a.Mail })
            .ToListAsync();

    public async Task<MailAccount?> FindAccountByIdAsync(int id) =>
        await _db.Queryable<MailAccount>().Where(a => a.Id == id).FirstAsync();

    // ========== 模板 ==========

    public async Task AddTemplateAsync(ReqAddMailTemplate req)
    {
        if (await _db.Queryable<MailTemplate>().AnyAsync(t => t.Code == req.Code)) throw new ApiException("模板编码已存在");
        var now = TimeUtil.NowUtc;
        await _db.Insertable(new MailTemplate
        {
            Code = req.Code, Name = req.Name, Nickname = req.Nickname, Title = req.Title,
            Content = req.Content, AccountId = req.AccountId, Status = req.Status,
            CreateTime = now, UpdateTime = now,
        }).ExecuteCommandAsync();
    }

    public async Task UpdateTemplateAsync(ReqUpdateMailTemplate req)
    {
        if (!await _db.Queryable<MailTemplate>().AnyAsync(t => t.Id == req.Id)) throw new ApiException("模板不存在");
        await _db.Updateable<MailTemplate>()
            .SetColumns(t => new MailTemplate
            {
                Code = req.Code, Name = req.Name, Nickname = req.Nickname, Title = req.Title,
                Content = req.Content, AccountId = req.AccountId, Status = req.Status, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(t => t.Id == req.Id).ExecuteCommandAsync();
    }

    public async Task DeleteTemplateAsync(int[] idArr) =>
        await _db.Deleteable<MailTemplate>().Where(t => idArr.Contains(t.Id)).ExecuteCommandAsync();

    public async Task<PageResult<MailTemplate>> TemplateListAsync(ReqMailTemplateList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<MailTemplate>()
            .WhereIF(!string.IsNullOrEmpty(req.Code), t => t.Code.Contains(req.Code!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), t => t.Status == req.Status)
            .OrderBy(t => t.CreateTime)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<MailTemplate>(rows, total);
    }

    public async Task<MailTemplate?> FindTemplateByIdAsync(int id) =>
        await _db.Queryable<MailTemplate>().Where(t => t.Id == id).FirstAsync();

    // ========== 日志 ==========

    public async Task<PageResult<MailLog>> LogListAsync(ReqMailLogList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<MailLog>()
            .WhereIF(!string.IsNullOrEmpty(req.ToMail), l => l.ToMail.Contains(req.ToMail!))
            .WhereIF(!string.IsNullOrEmpty(req.SendStatus), l => l.SendStatus == req.SendStatus)
            .OrderBy(l => l.Id, OrderByType.Desc)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<MailLog>(rows, total);
    }
}
