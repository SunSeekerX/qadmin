using Microsoft.AspNetCore.Http;
using StackExchange.Redis;
using ClientInfo = QAdmin.Common.ClientInfo;
using QAdmin.Common;
using QAdmin.Entities;
using QAdmin.Infrastructure.Redis;
using QAdmin.Infrastructure.Tenant;
using QAdmin.Modules.System;

namespace QAdmin.Modules.Login;

public sealed class AuthService
{
    private const int CaptchaThreshold = 3;

    private readonly IConnectionMultiplexer _mux;
    private readonly UserService _userService;
    private readonly CaptchaService _captcha;
    private readonly TenantService _tenantService;

    public AuthService(IConnectionMultiplexer mux, UserService userService, CaptchaService captcha, TenantService tenantService)
    {
        _mux = mux; _userService = userService; _captcha = captcha; _tenantService = tenantService;
    }

    private IDatabase Redis => _mux.GetDatabase();

    // 对齐 NestJS LocalStrategy.validate：先验证码门控（失败≥3次），再校验账号密码。
    // 验证码失败抛 '验证码错误' 不累加计数；validateUser 抛错才累加，成功清零。
    public async Task<SysUser> ValidateAsync(HttpContext ctx, ReqLogin req)
    {
        var ip = ClientInfo.GetIp(ctx);

        // [人工决策-2026-06-29 14:45:33] 多租户全端移植：登录租户以 tenant-id 头建立的上下文为准；body tenantId 仅作一致性兜底校验，
        // 缺失时抛 TENANT_MISSING。validTenant 后显式落上下文，使 FindByUserNameAsync 在该租户内查 user（对齐 NestJS LocalStrategy）
        if (TenantContext.Enabled)
        {
            var tenantId = TenantContext.Current;
            if (tenantId == null)
                throw BizErrors.BizError("TENANT_MISSING");
            if (req.TenantId != null && req.TenantId != tenantId.Value)
                throw BizErrors.BizError("TENANT_MISSING");
            await _tenantService.ValidTenantAsync(tenantId.Value);
            TenantContext.Current = tenantId.Value;
        }

        // checkCaptchaRequired：失败次数 >= 3 时强制验证码
        if (await CheckCaptchaRequiredAsync(ip))
            await CheckImgCaptchaAsync(req.Uuid, req.Code);

        try
        {
            var user = await ValidateUserAsync(req.Username, req.Password);
            await Redis.KeyDeleteAsync(RedisKeys.LoginAttempts(ip)); // resetLoginAttempts
            return user;
        }
        catch
        {
            await IncrAttemptsAsync(ip); // incrementLoginAttempts
            throw;
        }
    }

    // checkCaptchaRequired：失败次数 >= 3（登录页 /check-captcha-required 预检 + ValidateAsync 内部门控共用）
    public async Task<bool> CheckCaptchaRequiredAsync(string ip)
    {
        var attempts = await Redis.StringGetAsync(RedisKeys.LoginAttempts(ip));
        var n = attempts.IsNullOrEmpty ? 0 : (int)attempts;
        return n >= CaptchaThreshold;
    }

    // checkImgCaptcha：错误抛 CAPTCHA_ERROR，正确则一次性删除
    private async Task CheckImgCaptchaAsync(string? uuid, string? code)
    {
        var ok = await _captcha.VerifyAsync(uuid, code);
        if (!ok) throw BizErrors.BizError("CAPTCHA_ERROR");
    }

    // validateUser：用户名或密码错误均抛 USER_PASSWORD_ERROR（停用用户已被 FindByUserName 的 status='0' 过滤）
    private async Task<SysUser> ValidateUserAsync(string? username, string password)
    {
        var user = await _userService.FindByUserNameAsync(username ?? "");
        if (user == null) throw BizErrors.BizError("USER_PASSWORD_ERROR");
        if (!CryptoUtil.VerifyPassword(password, user.Salt, user.Password))
            throw BizErrors.BizError("USER_PASSWORD_ERROR");
        return user;
    }

    // incrementLoginAttempts：incr 后无条件刷新 TTL
    private async Task IncrAttemptsAsync(string ip)
    {
        var key = RedisKeys.LoginAttempts(ip);
        await Redis.StringIncrementAsync(key);
        await Redis.KeyExpireAsync(key, TimeSpan.FromSeconds(RedisKeyTtl.LoginAttempts));
    }
}
