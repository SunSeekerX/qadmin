namespace QAdmin.Modules.System;

// i18n 语言目录与翻译逻辑，对齐 NestJS src/common/i18n/{locales.ts,i18n.ts}。
// 语言目录等价芋道 message_xxx.properties；新增语言：加一个 key 到 Catalogs；新增文案：各语言都补同一 key。
// NestJS 用 I18nMiddleware(AsyncLocalStorage) 按 Accept-Language 建立请求语言上下文，
// 这里改为按需从请求头解析（无表、无副作用），行为等价。
public sealed class I18nService
{
    public const string DefaultLang = "zh-CN";

    private static readonly IReadOnlyDictionary<string, IReadOnlyDictionary<string, string>> Catalogs =
        new Dictionary<string, IReadOnlyDictionary<string, string>>
        {
            ["zh-CN"] = new Dictionary<string, string>
            {
                ["common.success"] = "操作成功",
                ["common.fail"] = "操作失败",
                ["common.unauthorized"] = "登录状态已过期",
                ["common.forbidden"] = "暂无权限访问，请联系管理员",
                ["common.not_found"] = "请求的资源不存在",
                ["user.not_exist"] = "用户不存在",
                ["user.password_error"] = "用户名或密码错误",
                ["user.disabled"] = "账号已被停用",
                ["captcha.error"] = "验证码错误",
                ["tenant.not_exist"] = "租户不存在",
                ["tenant.disabled"] = "租户【{name}】已被停用",
                ["tenant.expired"] = "租户【{name}】已过期",
                ["tenant.missing"] = "租户标识缺失，请选择租户后登录",
                ["tenant.changed"] = "租户信息已变更，请重新登录",
                ["user.info_changed"] = "用户信息已被修改",
                ["user.not_exist_or_deleted"] = "用户不存在或已被删除",
                ["common.validation_failed"] = "请求参数校验失败",
                // 校验文案：按 class-validator 约束名 + {property} 占位，与 NestJS 权威 locales.ts 逐字一致（跨后端统一）
                ["validation.isNotEmpty"] = "{property} 不能为空",
                ["validation.isString"] = "{property} 必须是字符串",
                ["validation.isNumber"] = "{property} 必须是数字",
                ["validation.isInt"] = "{property} 必须是整数",
                ["validation.isBoolean"] = "{property} 必须是布尔值",
                ["validation.isArray"] = "{property} 必须是数组",
                ["validation.isObject"] = "{property} 必须是对象",
                ["validation.isEmail"] = "{property} 必须是合法邮箱",
                ["validation.isEnum"] = "{property} 取值不在允许范围",
                ["validation.min"] = "{property} 小于允许的最小值",
                ["validation.max"] = "{property} 超过允许的最大值",
                ["validation.minLength"] = "{property} 长度不足",
                ["validation.maxLength"] = "{property} 长度超出限制",
                ["validation.matches"] = "{property} 格式不正确",
            },
            ["en-US"] = new Dictionary<string, string>
            {
                ["common.success"] = "Success",
                ["common.fail"] = "Operation failed",
                ["common.unauthorized"] = "Login expired",
                ["common.forbidden"] = "No permission, please contact admin",
                ["common.not_found"] = "Resource not found",
                ["user.not_exist"] = "User not found",
                ["user.password_error"] = "Wrong username or password",
                ["user.disabled"] = "Account disabled",
                ["captcha.error"] = "Captcha error",
                ["tenant.not_exist"] = "Tenant not found",
                ["tenant.disabled"] = "Tenant [{name}] disabled",
                ["tenant.expired"] = "Tenant [{name}] expired",
                ["tenant.missing"] = "Tenant identifier missing, please select a tenant to log in",
                ["tenant.changed"] = "Tenant changed, please log in again",
                ["user.info_changed"] = "User info has been changed",
                ["user.not_exist_or_deleted"] = "User not found or deleted",
                ["common.validation_failed"] = "Validation failed",
                // 校验文案：按 class-validator 约束名 + {property}，与 NestJS 权威逐字一致
                ["validation.isNotEmpty"] = "{property} should not be empty",
                ["validation.isString"] = "{property} must be a string",
                ["validation.isNumber"] = "{property} must be a number",
                ["validation.isInt"] = "{property} must be an integer",
                ["validation.isBoolean"] = "{property} must be a boolean",
                ["validation.isArray"] = "{property} must be an array",
                ["validation.isObject"] = "{property} must be an object",
                ["validation.isEmail"] = "{property} must be a valid email",
                ["validation.isEnum"] = "{property} is not a valid value",
                ["validation.min"] = "{property} is less than the minimum",
                ["validation.max"] = "{property} exceeds the maximum",
                ["validation.minLength"] = "{property} is too short",
                ["validation.maxLength"] = "{property} is too long",
                ["validation.matches"] = "{property} format is invalid",
            },
        };

    // 支持的语言列表（对齐 supportedLangs = Object.keys(catalogs)，保持插入顺序）
    public IReadOnlyList<string> SupportedLangs() => Catalogs.Keys.ToList();

    // 取整个语言包；未命中回退默认语言（对齐 getCatalog）
    public IReadOnlyDictionary<string, string> GetCatalog(string? lang) =>
        lang != null && Catalogs.TryGetValue(lang, out var c) ? c : Catalogs[DefaultLang];

    // 翻译：按指定语言查目录，缺失回退默认语言、再回退 key 本身；支持 {name} 占位（对齐 t）
    public string Translate(string lang, string key, IReadOnlyDictionary<string, string>? args = null) =>
        T(lang, key, args);

    // 翻译（无 lang）：用当前请求语言（LocaleContext.Current）渲染，供 service 层 BizErrors 在抛异常时调用
    // 对齐 Java I18nMessages.t(key,args)/NestJS t(key,args)：代码只抛 key，渲染在出口按当前 locale 完成
    public static string T(string key, IReadOnlyDictionary<string, string>? args = null) =>
        T(QAdmin.Common.LocaleContext.Current, key, args);

    // 翻译（指定语言，静态）：缺失回退默认语言→key 本身；支持 {name} 占位（对齐 NestJS t）
    public static string T(string lang, string key, IReadOnlyDictionary<string, string>? args = null)
    {
        string? text = null;
        if (Catalogs.TryGetValue(lang, out var cat)) cat.TryGetValue(key, out text);
        if (text == null) Catalogs[DefaultLang].TryGetValue(key, out text);
        text ??= key;
        if (args == null) return text;
        return global::System.Text.RegularExpressions.Regex.Replace(text, @"\{(\w+)\}",
            m => args.TryGetValue(m.Groups[1].Value, out var v) ? v : m.Value);
    }

    // 解析 Accept-Language：取首个语言标签，精确命中优先，再按前缀宽松匹配，否则默认（对齐 parseLang）
    public string ParseLang(string? header)
    {
        if (string.IsNullOrEmpty(header)) return DefaultLang;
        var first = header.Split(',')[0].Trim();
        if (first.Length == 0) return DefaultLang;
        return Match(first, DefaultLang);
    }

    // 匹配单个语言标签：精确命中 supported → 语言前缀宽松匹配（zh-CN→zh→zh-*）→ 默认（对齐 Java match）
    public static string Match(string tag, string defaultLang)
    {
        if (Catalogs.ContainsKey(tag)) return tag;
        var prefix = tag.Split('-')[0];
        foreach (var lang in Catalogs.Keys)
            if (lang.StartsWith(prefix, StringComparison.Ordinal)) return lang;
        return defaultLang;
    }
}
