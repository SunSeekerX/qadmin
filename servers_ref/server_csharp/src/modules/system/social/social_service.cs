using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using SqlSugar;
using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

// 社交登录服务（对齐 NestJS SocialService）：客户端配置 CRUD + 授权 URL 构造 + 回调换 token/拉用户信息 + 绑定/解绑
public sealed class SocialService
{
    private readonly ISqlSugarClient _db;
    private readonly IHttpClientFactory _httpFactory;

    public SocialService(ISqlSugarClient db, IHttpClientFactory httpFactory)
    {
        _db = db;
        _httpFactory = httpFactory;
    }

    // 取启用中的客户端配置，缺失/停用抛业务异常（文案逐字对齐 NestJS）
    private async Task<SocialClient> GetClientAsync(string type)
    {
        var client = await _db.Queryable<SocialClient>().Where(c => c.Type == type && c.Status == "0").FirstAsync();
        if (client == null) throw new ApiException($"社交平台[{type}]未配置或已停用");
        return client;
    }

    // 构建授权跳转地址（对齐 NestJS buildAuthorizeUrl）
    public async Task<string> BuildAuthorizeUrlAsync(string type, string redirectUri, string? state)
    {
        var client = await GetClientAsync(type);
        var query = string.Join("&",
            $"client_id={Uri.EscapeDataString(client.ClientId)}",
            $"redirect_uri={Uri.EscapeDataString(redirectUri ?? "")}",
            "response_type=code",
            $"scope={Uri.EscapeDataString(client.Scope ?? "")}",
            $"state={Uri.EscapeDataString(state ?? "")}");
        return $"{client.AuthorizeUrl}?{query}";
    }

    // 授权码换 token 再取用户信息，upsert 社交用户（标准 OAuth2 流程）
    public async Task<SocialUser> ExchangeUserAsync(string type, string code, string redirectUri)
    {
        var client = await GetClientAsync(type);
        var http = _httpFactory.CreateClient();

        // 1) 授权码换 access_token（application/x-www-form-urlencoded + Accept: application/json）
        var form = new FormUrlEncodedContent(new Dictionary<string, string>
        {
            ["client_id"] = client.ClientId,
            ["client_secret"] = client.ClientSecret,
            ["code"] = code,
            ["grant_type"] = "authorization_code",
            ["redirect_uri"] = redirectUri,
        });
        var tokenReq = new HttpRequestMessage(HttpMethod.Post, client.TokenUrl) { Content = form };
        tokenReq.Headers.TryAddWithoutValidation("Accept", "application/json");
        var tokenBody = await SendAsync(http, tokenReq);
        var accessToken = ReadJsonString(tokenBody, "access_token");
        if (string.IsNullOrEmpty(accessToken)) throw new ApiException("获取访问令牌失败");

        // 2) 拉用户信息（Bearer access_token）
        var userReq = new HttpRequestMessage(HttpMethod.Get, client.UserInfoUrl);
        userReq.Headers.TryAddWithoutValidation("Authorization", $"Bearer {accessToken}");
        userReq.Headers.TryAddWithoutValidation("Accept", "application/json");
        var userBody = await SendAsync(http, userReq);

        var openid = ReadJsonString(userBody, client.OpenidField);
        if (string.IsNullOrEmpty(openid)) throw new ApiException("获取社交用户标识失败");
        var nickname = ReadJsonString(userBody, client.NicknameField);
        var avatar = ReadJsonString(userBody, client.AvatarField);

        var now = TimeUtil.NowUtc;
        var social = await _db.Queryable<SocialUser>().Where(u => u.ClientType == type && u.Openid == openid).FirstAsync();
        if (social != null)
        {
            await _db.Updateable<SocialUser>()
                .SetColumns(u => new SocialUser { Nickname = nickname, Avatar = avatar, RawInfo = userBody, UpdateTime = now })
                .Where(u => u.Id == social.Id).ExecuteCommandAsync();
            social.Nickname = nickname;
            social.Avatar = avatar;
        }
        else
        {
            social = new SocialUser
            {
                ClientType = type, Openid = openid, Nickname = nickname, Avatar = avatar, RawInfo = userBody,
                CreateTime = now, UpdateTime = now,
            };
            social.Id = await _db.Insertable(social).ExecuteReturnIdentityAsync();
        }
        return social;
    }

    // 社交登录：换取社交用户并解析其绑定的后台用户编号，未绑定返回 null
    public async Task<int?> ResolveLoginUserAsync(string type, string code, string redirectUri)
    {
        var social = await ExchangeUserAsync(type, code, redirectUri);
        var bind = await _db.Queryable<SocialUserBind>()
            .Where(b => b.ClientType == type && b.SocialUserId == social.Id).FirstAsync();
        return bind?.UserId;
    }

    // 绑定第三方账号到当前用户（对齐 NestJS bind）
    public async Task BindAsync(int userId, string type, string code, string redirectUri)
    {
        var social = await ExchangeUserAsync(type, code, redirectUri);
        var exist = await _db.Queryable<SocialUserBind>()
            .Where(b => b.ClientType == type && b.SocialUserId == social.Id).FirstAsync();
        if (exist != null && exist.UserId != userId) throw new ApiException("该社交账号已绑定其他用户");
        if (exist != null) return;
        var now = TimeUtil.NowUtc;
        await _db.Insertable(new SocialUserBind
        {
            UserId = userId, ClientType = type, SocialUserId = social.Id, CreateTime = now, UpdateTime = now,
        }).ExecuteCommandAsync();
    }

    // 解绑
    public async Task UnbindAsync(int userId, string type) =>
        await _db.Deleteable<SocialUserBind>().Where(b => b.UserId == userId && b.ClientType == type).ExecuteCommandAsync();

    // 我的绑定列表
    public async Task<List<SocialUserBind>> MyBindsAsync(int userId) =>
        await _db.Queryable<SocialUserBind>().Where(b => b.UserId == userId).ToListAsync();

    // ========== 客户端配置 ==========

    public async Task AddClientAsync(ReqAddSocialClient req)
    {
        var now = TimeUtil.NowUtc;
        await _db.Insertable(new SocialClient
        {
            Name = req.Name, Type = req.Type, ClientId = req.ClientId, ClientSecret = req.ClientSecret,
            AuthorizeUrl = req.AuthorizeUrl, TokenUrl = req.TokenUrl, UserInfoUrl = req.UserInfoUrl, Scope = req.Scope,
            OpenidField = req.OpenidField, NicknameField = req.NicknameField, AvatarField = req.AvatarField,
            Status = req.Status, Remark = req.Remark, CreateTime = now, UpdateTime = now,
        }).ExecuteCommandAsync();
    }

    public async Task UpdateClientAsync(ReqUpdateSocialClient req)
    {
        var exist = await _db.Queryable<SocialClient>().Where(c => c.Id == req.Id).FirstAsync()
            ?? throw new ApiException("客户端配置不存在");
        // 出参打码后编辑回传的可能是打码值(纯 * 串)或留空，此时保持原密钥不覆盖（对齐 NestJS isMaskedOrEmpty）
        var clientSecret = IsMaskedOrEmpty(req.ClientSecret) ? exist.ClientSecret : req.ClientSecret;
        await _db.Updateable<SocialClient>()
            .SetColumns(c => new SocialClient
            {
                Name = req.Name, Type = req.Type, ClientId = req.ClientId, ClientSecret = clientSecret,
                AuthorizeUrl = req.AuthorizeUrl, TokenUrl = req.TokenUrl, UserInfoUrl = req.UserInfoUrl, Scope = req.Scope,
                OpenidField = req.OpenidField, NicknameField = req.NicknameField, AvatarField = req.AvatarField,
                Status = req.Status, Remark = req.Remark, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(c => c.Id == req.Id).ExecuteCommandAsync();
    }

    // 打码或为空判定：留空或纯 * 串视为"不修改"（对齐 NestJS isMaskedOrEmpty）
    private static bool IsMaskedOrEmpty(string? value) => string.IsNullOrEmpty(value) || Regex.IsMatch(value, @"^\*+$");

    public async Task DeleteClientAsync(int[] idArr) =>
        await _db.Deleteable<SocialClient>().Where(c => idArr.Contains(c.Id)).ExecuteCommandAsync();

    public async Task<PageResult<SocialClient>> ClientListAsync(ReqSocialClientList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<SocialClient>()
            .WhereIF(!string.IsNullOrEmpty(req.Name), c => c.Name.Contains(req.Name!))
            .WhereIF(!string.IsNullOrEmpty(req.Status), c => c.Status == req.Status)
            .OrderBy(c => c.CreateTime)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<SocialClient>(rows, total);
    }

    public async Task<SocialClient?> FindClientByIdAsync(int id) =>
        await _db.Queryable<SocialClient>().Where(c => c.Id == id).FirstAsync();

    // ========== OAuth HTTP 辅助 ==========

    // 发送请求并读取响应体文本，对齐 NestJS .json().catch(() => ({})) 的容错（失败返回空体后续按缺字段抛业务异常）
    private static async Task<string> SendAsync(HttpClient http, HttpRequestMessage req)
    {
        try
        {
            var resp = await http.SendAsync(req);
            return await resp.Content.ReadAsStringAsync();
        }
        catch (Exception e)
        {
            Serilog.Log.ForContext<SocialService>().Warning(e, "OAuth 请求失败");
            return "";
        }
    }

    // 从 JSON 文本顶层取字段并转字符串，对齐 NestJS String(json[field] ?? '')
    private static string ReadJsonString(string json, string field)
    {
        if (string.IsNullOrEmpty(json)) return "";
        try
        {
            using var doc = JsonDocument.Parse(json);
            if (doc.RootElement.ValueKind != JsonValueKind.Object) return "";
            if (!doc.RootElement.TryGetProperty(field, out var el)) return "";
            return el.ValueKind switch
            {
                JsonValueKind.String => el.GetString() ?? "",
                JsonValueKind.Null => "",
                JsonValueKind.Undefined => "",
                _ => el.GetRawText(),
            };
        }
        catch (Exception e)
        {
            Serilog.Log.ForContext<SocialService>().Warning(e, "解析 OAuth 响应失败");
            return "";
        }
    }
}
