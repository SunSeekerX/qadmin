using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using QAdmin.Config;

namespace QAdmin.Infrastructure.Jwt;

// JWT HS256，claims 与 NestJS 兼容：{ userId, pv, sid, tenantId, iat, sat, idle, exp }。
// 密钥必须与其它后端相同（空则启动失败，禁回退默认值）。
// 手写 HS256 编解码：跨后端共享的 dev 密钥仅 28 字节（<256 bit），Microsoft.IdentityModel
// 对 HS256 强制 >=256bit 会拒签；NestJS(jsonwebtoken)/Go/Rust 均直接用原始字节 HMAC 不校验长度，
// 故这里用原始 HMACSHA256 手写以产出与其它后端逐字节一致的 token。
public sealed class JwtService
{
    private readonly byte[] _key;
    private readonly int _period;
    private readonly int _idle;

    public JwtService(AppConfig cfg)
    {
        if (string.IsNullOrEmpty(cfg.App.JwtSecret))
            throw new InvalidOperationException("JwtSecret 未配置：必须设置与其它后端一致的非空密钥");
        _key = Encoding.UTF8.GetBytes(cfg.App.JwtSecret);
        _period = cfg.App.SessionMaxSeconds;
        _idle = cfg.App.SessionIdleSeconds;
    }

    private static string Base64UrlEncode(byte[] bytes) =>
        Convert.ToBase64String(bytes).TrimEnd('=').Replace('+', '-').Replace('/', '_');

    private static byte[] Base64UrlDecode(string input)
    {
        var s = input.Replace('-', '+').Replace('_', '/');
        switch (s.Length % 4) { case 2: s += "=="; break; case 3: s += "="; break; }
        return Convert.FromBase64String(s);
    }

    private byte[] Sign(string signingInput) =>
        new HMACSHA256(_key).ComputeHash(Encoding.UTF8.GetBytes(signingInput));

    public string Generate(long userId, int pv, string sid, int tenantId)
    {
        var now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
        var header = new { alg = "HS256", typ = "JWT" };
        var payload = new
        {
            userId,
            pv,
            sid,
            tenantId,
            iat = now,
            sat = now,
            idle = _idle,
            exp = now + _period,
        };
        var headerSeg = Base64UrlEncode(JsonSerializer.SerializeToUtf8Bytes(header));
        var payloadSeg = Base64UrlEncode(JsonSerializer.SerializeToUtf8Bytes(payload));
        var signingInput = headerSeg + "." + payloadSeg;
        var sig = Base64UrlEncode(Sign(signingInput));
        return signingInput + "." + sig;
    }

    public JwtClaims? Parse(string token, bool validateLifetime = true)
    {
        try
        {
            var parts = token.Split('.');
            if (parts.Length != 3) return null;
            var signingInput = parts[0] + "." + parts[1];
            var expected = Sign(signingInput);
            var actual = Base64UrlDecode(parts[2]);
            if (!CryptographicOperations.FixedTimeEquals(expected, actual)) return null;

            using var doc = JsonDocument.Parse(Base64UrlDecode(parts[1]));
            var root = doc.RootElement;
            var exp = root.GetProperty("exp").GetInt64();
            if (validateLifetime && DateTimeOffset.UtcNow.ToUnixTimeSeconds() >= exp) return null;
            var idle = root.TryGetProperty("idle", out var idleEl) ? idleEl.GetInt32() : 0;
            long userId = root.GetProperty("userId").GetInt64();
            int pv = root.TryGetProperty("pv", out var pvEl) ? pvEl.GetInt32() : 0;
            string sid = root.TryGetProperty("sid", out var sidEl) ? (sidEl.GetString() ?? "") : "";
            int tenantId = root.TryGetProperty("tenantId", out var tEl) ? tEl.GetInt32() : 0;
            return new JwtClaims(userId, pv, sid, tenantId, idle, exp * 1000);
        }
        catch
        {
            return null;
        }
    }
}

public readonly record struct JwtClaims(long UserId, int Pv, string Sid, int TenantId,
    int IdleSeconds, long MaxExpireAt, long IdleExpireAt = 0);
