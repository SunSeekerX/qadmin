using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;

namespace QAdmin.Modules.System;

// 国际化，对齐 NestJS I18nController（@Controller('system/i18n')）。三个接口均 @Public()→[AllowAnonymous]。
[ApiController]
[Route("system/i18n")]
public sealed class I18nController : ControllerBase
{
    private readonly I18nService _i18n;

    public I18nController(I18nService i18n) => _i18n = i18n;

    // 支持的语言列表，公开
    [HttpGet("langs")]
    [AllowAnonymous]
    public object Langs() => new { data = _i18n.SupportedLangs() };

    // 某语言的完整文案包，前端 i18n 拉取，公开
    [HttpGet("catalog/{lang}")]
    [AllowAnonymous]
    public object Catalog(string lang) => new { data = _i18n.GetCatalog(lang) };

    // 翻译单个 key（按 Accept-Language），公开。key 可空（空 key 对齐 NestJS 返回空串，不 400）
    [HttpGet("t")]
    [AllowAnonymous]
    public object Translate([FromQuery] string? key)
    {
        var lang = _i18n.ParseLang(Request.Headers.AcceptLanguage.ToString());
        return new { data = _i18n.Translate(lang, key ?? "") };
    }
}
