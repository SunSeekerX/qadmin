using QAdmin.Common;

namespace QAdmin.Modules.System;

// 统一业务错误码注册表（对齐 NestJS common/i18n/error_code.ts / Java BizErrors）
// 注册表 key = 对外语义错误码（写入信封 errCode 字段，语言无关，客户端可 key off 它）
// Def.Key = i18n catalog key（按当前请求语言渲染 msg，见 I18nService）
// Def.Status = 传给 ApiException 的 body code：500=默认(HTTP 200/body 500)；401=会话失效(HTTP 200/body 401，前端触发重登)；403/400 按 HTTP 语义
//
// [人工决策-2026-06-14 18:09:40] i18n 错误码路线对齐 NestJS：信封 errCode=语义码，注册表映射语义码→catalog key+status
public static class BizErrors
{
    // 错误码定义：catalog key + 状态码
    private readonly record struct Def(string Key, int Status);

    // 注册新错误码：加一行，并在 I18nService 各语言包补齐 Def.Key
    private static readonly IReadOnlyDictionary<string, Def> Registry = new Dictionary<string, Def>
    {
        // 登录流程（默认状态码：HTTP 200 / body code 500）
        ["CAPTCHA_ERROR"] = new("captcha.error", 500),
        ["USER_PASSWORD_ERROR"] = new("user.password_error", 500),
        ["TENANT_MISSING"] = new("tenant.missing", 500),
        // 会话/令牌校验失败（body code 401，前端触发重新登录）
        ["SESSION_EXPIRED"] = new("common.unauthorized", 401),
        ["USER_INFO_CHANGED"] = new("user.info_changed", 401),
        ["USER_NOT_EXIST"] = new("user.not_exist_or_deleted", 401),
        ["USER_DISABLED"] = new("user.disabled", 401),
        ["TENANT_CHANGED"] = new("tenant.changed", 401),
        // 通用
        ["FORBIDDEN"] = new("common.forbidden", 403),
        ["NOT_FOUND"] = new("common.not_found", 500),
        ["VALIDATION_FAILED"] = new("common.validation_failed", 400),
        // 租户校验失败（认证链路 validTenant：不存在/停用/过期拒绝登录 → 403；disabled/expired 文案带 {name} 占位）
        ["TENANT_NOT_EXIST"] = new("tenant.not_exist", 403),
        ["TENANT_DISABLED"] = new("tenant.disabled", 403),
        ["TENANT_EXPIRED"] = new("tenant.expired", 403),
    };

    // 抛业务异常：errCode = 对外语义码，msg 按当前请求语言渲染（对齐 NestJS bizError / Java BizErrors.bizError）
    public static ApiException BizError(string code, IReadOnlyDictionary<string, string>? args = null)
    {
        if (!Registry.TryGetValue(code, out var def)) throw new ArgumentException($"未注册的业务错误码: {code}");
        return new ApiException(I18nService.T(def.Key, args), def.Status, code);
    }

    // 校验失败（对齐 NestJS common/i18n/error_code.ts validationError）：errCode 恒为 VALIDATION_FAILED、status 400，
    // 但 msg 优先按约束名翻成具体文案 validation.{constraintName}（带 {property} 插值），命中不了再回退通用 common.validation_failed。
    // constraintName 取 class-validator 约束名风格：isNotEmpty / min / max / isInt / isEnum ...（catalog 见 I18nService）
    public static ApiException ValidationError(string? constraintName = null, string? property = null)
    {
        var status = Registry["VALIDATION_FAILED"].Status;
        var args = new Dictionary<string, string> { ["property"] = property ?? "" };
        if (!string.IsNullOrEmpty(constraintName))
        {
            var key = $"validation.{constraintName}";
            var rendered = I18nService.T(key, args);
            if (rendered != key) return new ApiException(rendered, status, "VALIDATION_FAILED"); // 命中具体约束文案
        }
        return new ApiException(I18nService.T("common.validation_failed"), status, "VALIDATION_FAILED");
    }
}
