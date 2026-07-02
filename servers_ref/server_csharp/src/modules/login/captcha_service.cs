using System.Text;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Infrastructure.Redis;

namespace QAdmin.Modules.Login;

// 算术验证码（对齐 NestJS svgCaptcha.createMathExpr）：图片是 SVG，存的是答案。
public sealed class CaptchaService
{
    private readonly IConnectionMultiplexer _mux;
    public CaptchaService(IConnectionMultiplexer mux) => _mux = mux;

    // 登录场景仅在同 IP 失败达阈值后才需要验证码；force=true 的场景（如租户自助注册）强制下发，防滥用。
    // captchaRequired 由调用方按同 IP 失败次数预判（AuthService.CheckCaptchaRequiredAsync），避免与 AuthService 循环依赖。
    public async Task<object> CreateAsync(bool force, bool captchaRequired)
    {
        var captchaEnabled = force || captchaRequired;
        if (!captchaEnabled) return new { captchaEnabled = false };

        var rng = Random.Shared;
        int a = rng.Next(1, 10), b = rng.Next(1, 10);
        var answer = (a + b).ToString();
        var uuid = Guid.NewGuid().ToString("N");
        var svg = RenderSvg($"{a} + {b} = ?");

        await _mux.GetDatabase().StringSetAsync(RedisKeys.CaptchaImg(uuid), answer, TimeSpan.FromSeconds(RedisKeyTtl.Captcha));
        return new { captchaEnabled = true, img = svg, uuid };
    }

    // 对齐 NestJS checkImgCaptcha：result 为空或大小写无关不匹配则失败（不删 key，可重试）；匹配才删除
    public async Task<bool> VerifyAsync(string? uuid, string? code)
    {
        if (string.IsNullOrEmpty(uuid) || string.IsNullOrEmpty(code)) return false;
        var db = _mux.GetDatabase();
        var key = RedisKeys.CaptchaImg(uuid);
        var stored = await db.StringGetAsync(key);
        if (stored.IsNullOrEmpty) return false;
        if (!string.Equals(stored.ToString(), code, StringComparison.OrdinalIgnoreCase)) return false;
        await db.KeyDeleteAsync(key);
        return true;
    }

    private static string RenderSvg(string text)
    {
        var sb = new StringBuilder();
        sb.Append("<svg xmlns='http://www.w3.org/2000/svg' width='115' height='38' viewBox='0,0,115,38'>");
        sb.Append("<rect width='115' height='38' fill='#f0f2f5'/>");
        var escaped = global::System.Security.SecurityElement.Escape(text);
        sb.Append($"<text x='12' y='26' font-size='22' font-family='Arial' fill='#333'>{escaped}</text>");
        // 干扰线
        var rng = Random.Shared;
        for (int i = 0; i < 3; i++)
            sb.Append($"<line x1='{rng.Next(0, 115)}' y1='{rng.Next(0, 38)}' x2='{rng.Next(0, 115)}' y2='{rng.Next(0, 38)}' stroke='#{rng.Next(0x100000, 0xFFFFFF):x6}' stroke-width='1'/>");
        sb.Append("</svg>");
        return sb.ToString();
    }
}
