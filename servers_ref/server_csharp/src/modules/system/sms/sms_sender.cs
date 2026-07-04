using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

// 短信发送器，等价芋道 SmsClient（对齐 NestJS sms_sender.ts）
// 内置渠道：debug（仅打印，开发用）/ http（通用 HTTP 网关）/ aliyun / tencent
// 扩展新渠道：实现 ISmsSender 并在 SmsSenderFactory.Create 注册即可
// C# 侧无统一 HTTP 封装，按约定用 HttpClient（单例复用）

public readonly struct SmsSendResult
{
    public bool Success { get; init; }

    // 成功时 NestJS 不带 error 字段（{ success: true }），故 null 不序列化以对齐
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Error { get; init; }
}

public interface ISmsSender
{
    Task<SmsSendResult> SendAsync(SmsChannel channel, string mobile, string content, string apiTemplateId, Dictionary<string, object> prms);
}

// ========== 签名工具 ==========

internal static class SmsSign
{
    internal static readonly HttpClient Http = new();

    internal static string Sha256Hex(string data)
    {
        var bytes = SHA256.HashData(Encoding.UTF8.GetBytes(data));
        var sb = new StringBuilder(bytes.Length * 2);
        foreach (var b in bytes) sb.Append(b.ToString("x2"));
        return sb.ToString();
    }

    internal static byte[] Hmac256(byte[] key, string data) => new HMACSHA256(key).ComputeHash(Encoding.UTF8.GetBytes(data));
    internal static byte[] Hmac256(string key, string data) => Hmac256(Encoding.UTF8.GetBytes(key), data);

    internal static string Hex(byte[] bytes)
    {
        var sb = new StringBuilder(bytes.Length * 2);
        foreach (var b in bytes) sb.Append(b.ToString("x2"));
        return sb.ToString();
    }

    // 阿里云 RPC 风格 percent 编码（空格→%20，*→%2A，~ 保留）。对齐 JS encodeURIComponent + 替换
    internal static string PercentCode(string str)
    {
        // JS encodeURIComponent 不转义 A-Za-z0-9 - _ . ! ~ * ' ( )，再手动替换 ! ' ( ) *
        const string unreserved = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.!~*'()";
        var sb = new StringBuilder();
        foreach (var b in Encoding.UTF8.GetBytes(str))
        {
            var c = (char)b;
            if (unreserved.IndexOf(c) >= 0) sb.Append(c);
            else sb.Append('%').Append(b.ToString("X2"));
        }
        return sb.ToString()
            .Replace("!", "%21")
            .Replace("'", "%27")
            .Replace("(", "%28")
            .Replace(")", "%29")
            .Replace("*", "%2A");
    }
}

// ========== 内置渠道 ==========

internal sealed class DebugSender : ISmsSender
{
    public Task<SmsSendResult> SendAsync(SmsChannel channel, string mobile, string content, string apiTemplateId, Dictionary<string, object> prms)
    {
        Serilog.Log.ForContext<DebugSender>().Information("-> {Mobile}: {Content}", mobile, content);
        return Task.FromResult(new SmsSendResult { Success = true });
    }
}

internal sealed class HttpSender : ISmsSender
{
    public async Task<SmsSendResult> SendAsync(SmsChannel channel, string mobile, string content, string apiTemplateId, Dictionary<string, object> prms)
    {
        if (string.IsNullOrEmpty(channel.ApiUrl)) return new SmsSendResult { Success = false, Error = "http 渠道未配置网关地址" };
        var payload = JsonSerializer.Serialize(new { mobile, content, signature = channel.Signature, apiKey = channel.ApiKey, apiTemplateId, @params = prms });
        using var reqMsg = new HttpRequestMessage(HttpMethod.Post, channel.ApiUrl)
        {
            Content = new StringContent(payload, Encoding.UTF8, "application/json"),
        };
        var res = await SmsSign.Http.SendAsync(reqMsg);
        if (!res.IsSuccessStatusCode) return new SmsSendResult { Success = false, Error = $"网关返回 {(int)res.StatusCode}" };
        return new SmsSendResult { Success = true };
    }
}

// 阿里云短信（Dysmsapi V3，签名算法 ACS3-HMAC-SHA256）
// 渠道字段：apiKey=AccessKeyId，apiSecret=AccessKeySecret，signature=短信签名；模板 apiTemplateId=TemplateCode
internal sealed class AliyunSender : ISmsSender
{
    private const string Host = "dysmsapi.aliyuncs.com";
    private const string Version = "2017-05-25";

    public async Task<SmsSendResult> SendAsync(SmsChannel channel, string mobile, string content, string apiTemplateId, Dictionary<string, object> prms)
    {
        if (string.IsNullOrEmpty(channel.ApiKey) || string.IsNullOrEmpty(channel.ApiSecret)) return new SmsSendResult { Success = false, Error = "aliyun 渠道未配置 apiKey/apiSecret" };
        if (string.IsNullOrEmpty(channel.Signature)) return new SmsSendResult { Success = false, Error = "aliyun 渠道未配置短信签名" };

        // 1. 业务参数（key 升序），RPC 接口 query 拼在 URL 上、body 为空
        var query = new SortedDictionary<string, string>(StringComparer.Ordinal)
        {
            ["PhoneNumbers"] = mobile,
            ["SignName"] = channel.Signature,
            ["TemplateCode"] = apiTemplateId,
            ["TemplateParam"] = JsonSerializer.Serialize(prms ?? new Dictionary<string, object>()),
        };
        var canonicalQuery = string.Join("&", query.Select(kv => $"{SmsSign.PercentCode(kv.Key)}={SmsSign.PercentCode(kv.Value)}"));

        // 2. 空请求体的哈希
        var hashedPayload = SmsSign.Sha256Hex("");

        // 3. 规范化请求头（host + x-acs-*）
        var date = DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ss") + "Z";
        var headers = new SortedDictionary<string, string>(StringComparer.Ordinal)
        {
            ["host"] = Host,
            ["x-acs-version"] = Version,
            ["x-acs-action"] = "SendSms",
            ["x-acs-date"] = date,
            ["x-acs-signature-nonce"] = Guid.NewGuid().ToString(),
            ["x-acs-content-sha256"] = hashedPayload,
        };
        var canonicalHeaders = string.Concat(headers.Select(kv => $"{kv.Key}:{kv.Value.Trim()}\n"));
        var signedHeaders = string.Join(";", headers.Keys);

        // 4. 计算 Authorization 签名
        var canonicalRequest = string.Join("\n", "POST", "/", canonicalQuery, canonicalHeaders, signedHeaders, hashedPayload);
        var stringToSign = "ACS3-HMAC-SHA256\n" + SmsSign.Sha256Hex(canonicalRequest);
        var signature = SmsSign.Hex(SmsSign.Hmac256(channel.ApiSecret, stringToSign));
        var authorization = $"ACS3-HMAC-SHA256 Credential={channel.ApiKey}, SignedHeaders={signedHeaders}, Signature={signature}";

        // 5. 发起请求
        using var reqMsg = new HttpRequestMessage(HttpMethod.Post, $"https://{Host}/?{canonicalQuery}")
        {
            Content = new StringContent("", Encoding.UTF8),
        };
        foreach (var kv in headers)
        {
            if (kv.Key == "host") continue; // Host 由 HttpClient 自动设置
            reqMsg.Headers.TryAddWithoutValidation(kv.Key, kv.Value);
        }
        reqMsg.Headers.TryAddWithoutValidation("Authorization", authorization);
        var res = await SmsSign.Http.SendAsync(reqMsg);
        var data = await ParseJsonAsync(res);
        if (data.TryGetProperty("Code", out var code) && code.GetString() == "OK") return new SmsSendResult { Success = true };
        var codeStr = data.TryGetProperty("Code", out var c) ? c.GetString() : null;
        var msgStr = data.TryGetProperty("Message", out var m) ? m.GetString() : null;
        return new SmsSendResult { Success = false, Error = $"{codeStr ?? ((int)res.StatusCode).ToString()}: {msgStr ?? "阿里云短信发送失败"}" };
    }

    private static async Task<JsonElement> ParseJsonAsync(HttpResponseMessage res)
    {
        try
        {
            var body = await res.Content.ReadAsStringAsync();
            return JsonDocument.Parse(body).RootElement.Clone();
        }
        catch
        {
            return JsonDocument.Parse("{}").RootElement.Clone();
        }
    }
}

// 腾讯云短信（签名方法 v3，TC3-HMAC-SHA256）
// 渠道字段：apiKey="secretId sdkAppId"，apiSecret=SecretKey，signature=SignName；模板 apiTemplateId=TemplateId
internal sealed class TencentSender : ISmsSender
{
    private const string Host = "sms.tencentcloudapi.com";
    private const string Version = "2021-01-11";
    private const string Region = "ap-guangzhou";

    public async Task<SmsSendResult> SendAsync(SmsChannel channel, string mobile, string content, string apiTemplateId, Dictionary<string, object> prms)
    {
        var parts = (channel.ApiKey ?? "").Trim().Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        var secretId = parts.Length > 0 ? parts[0] : null;
        var sdkAppId = parts.Length > 1 ? parts[1] : null;
        if (string.IsNullOrEmpty(secretId) || string.IsNullOrEmpty(sdkAppId)) return new SmsSendResult { Success = false, Error = "tencent 渠道 apiKey 需配置为 \"secretId sdkAppId\"" };
        if (string.IsNullOrEmpty(channel.ApiSecret)) return new SmsSendResult { Success = false, Error = "tencent 渠道未配置 apiSecret" };

        // 1. 请求体（TemplateParamSet 按顺序取参数值）
        const string action = "SendSms";
        var body = new
        {
            PhoneNumberSet = new[] { mobile },
            SmsSdkAppId = sdkAppId,
            SignName = channel.Signature,
            TemplateId = apiTemplateId,
            TemplateParamSet = (prms ?? new Dictionary<string, object>()).Values.Select(v => v?.ToString() ?? "").ToArray(),
        };
        var bodyJson = JsonSerializer.Serialize(body);

        // 2. 规范化请求与签名
        var timestamp = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        var date = DateTimeOffset.FromUnixTimeSeconds(timestamp).UtcDateTime.ToString("yyyy-MM-dd");
        var canonicalHeaders = $"content-type:application/json; charset=utf-8\nhost:{Host}\nx-tc-action:{action.ToLowerInvariant()}\n";
        const string signedHeaders = "content-type;host;x-tc-action";
        var canonicalRequest = string.Join("\n", "POST", "/", "", canonicalHeaders, signedHeaders, SmsSign.Sha256Hex(bodyJson));
        var credentialScope = $"{date}/sms/tc3_request";
        var stringToSign = $"TC3-HMAC-SHA256\n{timestamp}\n{credentialScope}\n{SmsSign.Sha256Hex(canonicalRequest)}";

        var secretDate = SmsSign.Hmac256("TC3" + channel.ApiSecret, date);
        var secretService = SmsSign.Hmac256(secretDate, "sms");
        var secretSigning = SmsSign.Hmac256(secretService, "tc3_request");
        var signature = SmsSign.Hex(SmsSign.Hmac256(secretSigning, stringToSign));

        // 3. 发起请求
        using var reqMsg = new HttpRequestMessage(HttpMethod.Post, $"https://{Host}")
        {
            Content = new StringContent(bodyJson, Encoding.UTF8, "application/json"),
        };
        reqMsg.Content.Headers.ContentType = new global::System.Net.Http.Headers.MediaTypeHeaderValue("application/json") { CharSet = "utf-8" };
        reqMsg.Headers.TryAddWithoutValidation("X-TC-Action", action);
        reqMsg.Headers.TryAddWithoutValidation("X-TC-Timestamp", timestamp.ToString());
        reqMsg.Headers.TryAddWithoutValidation("X-TC-Version", Version);
        reqMsg.Headers.TryAddWithoutValidation("X-TC-Region", Region);
        reqMsg.Headers.TryAddWithoutValidation("Authorization", $"TC3-HMAC-SHA256 Credential={secretId}/{credentialScope}, SignedHeaders={signedHeaders}, Signature={signature}");
        var res = await SmsSign.Http.SendAsync(reqMsg);

        JsonElement data;
        try { data = JsonDocument.Parse(await res.Content.ReadAsStringAsync()).RootElement.Clone(); }
        catch { data = JsonDocument.Parse("{}").RootElement.Clone(); }
        if (!data.TryGetProperty("Response", out var response)) return new SmsSendResult { Success = false, Error = "腾讯云短信发送失败" };
        if (response.TryGetProperty("Error", out var err))
            return new SmsSendResult { Success = false, Error = $"{err.GetProperty("Code").GetString()}: {err.GetProperty("Message").GetString()}" };
        if (response.TryGetProperty("SendStatusSet", out var set) && set.ValueKind == JsonValueKind.Array && set.GetArrayLength() > 0)
        {
            var first = set[0];
            var sendCode = first.TryGetProperty("Code", out var sc) ? sc.GetString() : null;
            if (sendCode == "Ok") return new SmsSendResult { Success = true };
            var sendMsg = first.TryGetProperty("Message", out var sm) ? sm.GetString() : null;
            return new SmsSendResult { Success = false, Error = $"{sendCode}: {sendMsg}" };
        }
        return new SmsSendResult { Success = false, Error = "腾讯云短信发送失败" };
    }
}

internal sealed class UnsupportedSender : ISmsSender
{
    private readonly string _code;
    public UnsupportedSender(string code) => _code = code;
    public Task<SmsSendResult> SendAsync(SmsChannel channel, string mobile, string content, string apiTemplateId, Dictionary<string, object> prms) =>
        Task.FromResult(new SmsSendResult { Success = false, Error = $"短信渠道[{_code}]暂未实现，请使用 debug/http/aliyun/tencent 或扩展 sms_sender" });
}

public static class SmsSenderFactory
{
    public static ISmsSender Create(string code) => code switch
    {
        "http" => new HttpSender(),
        "debug" => new DebugSender(),
        "aliyun" => new AliyunSender(),
        "tencent" => new TencentSender(),
        _ => new UnsupportedSender(code),
    };
}
