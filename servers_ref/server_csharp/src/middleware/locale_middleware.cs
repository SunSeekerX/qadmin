using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Modules.System;

namespace QAdmin.Middleware;

// 请求级 locale 协商（i18n 契约）：入口按解析顺序选语言写 LocaleContext，供 service 层 BizErrors 渲染
// 解析顺序：I18nForceLang（强制，优先级最高）> x-lang 头 / ?lang= > Accept-Language 首标签 > 默认；匹配 精确→前缀→默认
// I18nEnabled=false → 直接用默认语言（不看请求头，大陆专用部署）
// 放在 JwtAuthMiddleware 之前，保证鉴权/权限异常也能按当前 locale 渲染
public sealed class LocaleMiddleware
{
    private readonly RequestDelegate _next;
    private readonly bool _enabled;
    private readonly string _defaultLang;
    private readonly string? _forceLang;

    public LocaleMiddleware(RequestDelegate next, AppConfig cfg)
    {
        _next = next;
        _enabled = cfg.App.I18nEnabled;
        _defaultLang = cfg.App.I18nDefaultLang;
        _forceLang = cfg.App.I18nForceLang;
    }

    public async Task Invoke(HttpContext ctx)
    {
        LocaleContext.Current = Negotiate(ctx);
        await _next(ctx);
    }

    private string Negotiate(HttpContext ctx)
    {
        // 强制语言：优先级最高，即使 enabled 也锁定该语言
        if (!string.IsNullOrWhiteSpace(_forceLang)) return I18nService.Match(_forceLang.Trim(), _defaultLang);
        // 关闭协商：永远用默认语言
        if (!_enabled) return _defaultLang;

        // 1) 显式 x-lang 头 / ?lang= 优先
        var explicitLang = ctx.Request.Headers["x-lang"].FirstOrDefault();
        if (string.IsNullOrWhiteSpace(explicitLang)) explicitLang = ctx.Request.Query["lang"].FirstOrDefault();
        if (!string.IsNullOrWhiteSpace(explicitLang)) return I18nService.Match(explicitLang.Trim(), _defaultLang);

        // 2) Accept-Language 首标签
        var accept = ctx.Request.Headers.AcceptLanguage.ToString();
        if (!string.IsNullOrWhiteSpace(accept))
        {
            var first = accept.Split(',')[0].Trim();
            if (first.Length > 0) return I18nService.Match(first, _defaultLang);
        }

        // 3) 默认
        return _defaultLang;
    }
}
