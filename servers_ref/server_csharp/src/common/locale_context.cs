namespace QAdmin.Common;

// 请求级当前语言上下文（AsyncLocal），由 LocaleMiddleware 在请求入口写入
// 对齐 NestJS i18n.ts 的 AsyncLocalStorage / Java LocaleContext(ThreadLocal)：
// service 层 BizErrors.BizError 据此把 i18n key 翻成当前请求语言的人话，无需逐层传 lang
public static class LocaleContext
{
    private static readonly AsyncLocal<string?> Holder = new();

    // 当前请求语言；未设置回退默认语言（I18nService.DefaultLang）
    public static string Current
    {
        get => Holder.Value ?? Modules.System.I18nService.DefaultLang;
        set => Holder.Value = value;
    }
}
