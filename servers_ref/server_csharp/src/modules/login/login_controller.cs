using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Infrastructure.Jwt;

namespace QAdmin.Modules.Login;

[ApiController]
[Route("")]
public sealed class LoginController : ControllerBase
{
    private readonly LoginService _login;
    private readonly AuthService _auth;
    private readonly CaptchaService _captcha;

    public LoginController(LoginService login, AuthService auth, CaptchaService captcha)
    {
        _login = login; _auth = auth; _captcha = captcha;
    }

    [HttpGet("captchaImage")]
    [AllowAnonymous]
    public async Task<object> CaptchaImage([FromQuery] string? scene = null)
    {
        // scene=register：租户自助注册强制下发验证码（防滥用）；其余场景按登录失败次数判定
        var force = scene == "register";
        var captchaRequired = await _auth.CheckCaptchaRequiredAsync(ClientInfo.GetIp(HttpContext));
        return await _captcha.CreateAsync(force, captchaRequired);
    }

    // 是否需要验证码（同 IP 登录失败达阈值才需要），登录页据此决定是否显示
    [HttpGet("check-captcha-required")]
    [AllowAnonymous]
    public async Task<object> CheckCaptchaRequired()
        => new { captchaRequired = await _auth.CheckCaptchaRequiredAsync(ClientInfo.GetIp(HttpContext)) };

    [HttpPost("login")]
    [AllowAnonymous]
    public async Task<object> Login([FromBody] ReqLogin req)
    {
        try
        {
            var user = await _auth.ValidateAsync(HttpContext, req);
            return await _login.IssueTokenAsync(HttpContext, user);
        }
        catch (ApiException e)
        {
            await _login.WriteLoginFailAsync(HttpContext, req.Username, e.Message);
            throw;
        }
    }

    [HttpGet("getInfo")]
    public async Task<object> GetInfo() => await _login.GetInfoAsync((int)HttpContext.UserId());

    [HttpGet("getRouters")]
    public async Task<object> GetRouters() => new { data = await _login.GetRoutersAsync((int)HttpContext.UserId()) };

    [HttpPost("session/heartbeat")]
    public object Heartbeat()
    {
        var claims = (JwtClaims)HttpContext.Items[typeof(JwtClaims)]!;
        return new { data = new { idleExpireAt = claims.IdleExpireAt, maxExpireAt = claims.MaxExpireAt } };
    }

    [HttpPost("logout")]
    [AllowAnonymous]
    public async Task<object?> Logout([FromHeader(Name = "Authorization")] string? authorization)
    {
        // 只处理合法 Bearer 头，畸形/过短头直接忽略（避免 authorization[7..] 越界）
        if (!string.IsNullOrEmpty(authorization) && authorization.StartsWith("Bearer ", StringComparison.OrdinalIgnoreCase))
            await _login.LogoutAsync(authorization["Bearer ".Length..]);
        return null;
    }
}
