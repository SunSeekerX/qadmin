import Vapor

// i18n 错误码契约 —— 逐字对齐 NestJS error_code.ts + locales.ts。
// errCode（语义码，语言无关）→ catalog key → status，跨后端逐字一致。
// 信封：{ code, msg, errCode? }；code ∈ {200,400,401,403,500}；401/500 → HTTP 200，403/400 → HTTP=code。

struct BizErrorDef {
    let key: String     // catalog key
    let status: Int     // body code（省略默认 500）
}

// 错误码注册表（对齐 NestJS bizErrors）
enum BizErrors {
    static let registry: [String: BizErrorDef] = [
        // 登录流程（默认 body code 500 / HTTP 200）
        "CAPTCHA_ERROR": .init(key: "captcha.error", status: 500),
        "USER_PASSWORD_ERROR": .init(key: "user.password_error", status: 500),
        "TENANT_MISSING": .init(key: "tenant.missing", status: 500),
        // 会话/令牌校验失败（body code 401，前端触发重新登录）
        "SESSION_EXPIRED": .init(key: "common.unauthorized", status: 401),
        "USER_INFO_CHANGED": .init(key: "user.info_changed", status: 401),
        "USER_NOT_EXIST": .init(key: "user.not_exist_or_deleted", status: 401),
        "USER_DISABLED": .init(key: "user.disabled", status: 401),
        "TENANT_CHANGED": .init(key: "tenant.changed", status: 401),
        // 通用
        "FORBIDDEN": .init(key: "common.forbidden", status: 403),
        // 权限/角色不足（对齐 NestJS ApiException('暂无权限访问...')：body code 500 / HTTP 200，非 403）
        "FORBIDDEN_ACCESS": .init(key: "common.forbidden", status: 500),
        "NOT_FOUND": .init(key: "common.not_found", status: 500),
        "VALIDATION_FAILED": .init(key: "common.validation_failed", status: 400),
        // 租户校验（认证链路 validTenant → 403）
        "TENANT_NOT_EXIST": .init(key: "tenant.not_exist", status: 403),
        "TENANT_DISABLED": .init(key: "tenant.disabled", status: 403),
        "TENANT_EXPIRED": .init(key: "tenant.expired", status: 403),
    ]
}

// 业务异常：抛出后由 ErrorMiddleware 渲染为信封。msg 按当前请求语言渲染。
struct BizError: AbortError {
    let bizCode: String
    let code: Int          // body code
    let messageText: String
    let args: [String: String]

    // AbortError 协议：HTTP 状态——401/500 → 200，403/400 → code
    var status: HTTPResponseStatus {
        switch code {
        case 401, 500: return .ok
        case 403: return .forbidden
        case 400: return .badRequest
        default: return HTTPResponseStatus(statusCode: code)
        }
    }
    var reason: String { messageText }
}

// 抛业务异常（按语义码 + 当前请求语言渲染 msg）
func bizError(_ code: String, lang: String, args: [String: String] = [:]) -> BizError {
    guard let def = BizErrors.registry[code] else {
        return BizError(bizCode: code, code: 500, messageText: code, args: args)
    }
    let msg = I18nCatalog.translate(def.key, lang: lang, args: args)
    return BizError(bizCode: code, code: def.status, messageText: msg, args: args)
}

// 业务校验异常（对齐 NestJS ApiException('硬编码中文')：body code 500 / HTTP 200，无 errCode）。
// RBAC service 内的存在性/归属/受保护账号等校验直接抛出，消息逐字对齐 NestJS。
func apiError(_ message: String) -> BizError {
    BizError(bizCode: "", code: 500, messageText: message, args: [:])
}

// 输入校验辅助（对齐 NestJS class-validator：超限/非法一律 VALIDATION_FAILED → HTTP 400 + errCode）。
// Controller decode DTO 后调用；nil 值放过（可选字段由 DTO 可选性/默认值处理）。
extension Request {
    // 字段最大长度校验（对齐 @MaxLength）
    func assertMaxLen(_ value: String?, _ max: Int) throws {
        if let value, value.count > max { throw bizError("VALIDATION_FAILED", lang: requestLang) }
    }

    // 枚举取值校验（对齐 @IsIn）
    func assertEnum(_ value: String?, _ allowed: [String]) throws {
        if let value, !allowed.contains(value) { throw bizError("VALIDATION_FAILED", lang: requestLang) }
    }
}

// i18n 语言目录 —— key 逐字对齐 NestJS locales.ts，至少 zh-CN + en-US。
enum I18nCatalog {
    static let defaultLang = "zh-CN"

    static let catalogs: [String: [String: String]] = [
        "zh-CN": [
            "common.success": "操作成功",
            "common.fail": "操作失败",
            "common.unauthorized": "登录状态已过期",
            "common.forbidden": "暂无权限访问，请联系管理员",
            "common.not_found": "请求的资源不存在",
            "user.not_exist": "用户不存在",
            "user.password_error": "用户名或密码错误",
            "user.disabled": "账号已被停用",
            "captcha.error": "验证码错误",
            "tenant.not_exist": "租户不存在",
            "tenant.disabled": "租户【{name}】已被停用",
            "tenant.expired": "租户【{name}】已过期",
            "tenant.missing": "租户标识缺失，请选择租户后登录",
            "tenant.changed": "租户信息已变更，请重新登录",
            "user.info_changed": "用户信息已被修改",
            "user.not_exist_or_deleted": "用户不存在或已被删除",
            "common.validation_failed": "请求参数校验失败",
        ],
        "en-US": [
            "common.success": "Success",
            "common.fail": "Operation failed",
            "common.unauthorized": "Login expired",
            "common.forbidden": "No permission, please contact admin",
            "common.not_found": "Resource not found",
            "user.not_exist": "User not found",
            "user.password_error": "Wrong username or password",
            "user.disabled": "Account disabled",
            "captcha.error": "Captcha error",
            "tenant.not_exist": "Tenant not found",
            "tenant.disabled": "Tenant [{name}] disabled",
            "tenant.expired": "Tenant [{name}] expired",
            "tenant.missing": "Tenant identifier missing, please select a tenant to log in",
            "tenant.changed": "Tenant changed, please log in again",
            "user.info_changed": "User info has been changed",
            "user.not_exist_or_deleted": "User not found or deleted",
            "common.validation_failed": "Validation failed",
        ],
    ]

    // 按 catalog key + 语言渲染，缺失回退到 defaultLang，再回退 key 本身；支持 {name} 占位
    static func translate(_ key: String, lang: String, args: [String: String] = [:]) -> String {
        let resolved = resolveLang(lang)
        let table = catalogs[resolved] ?? catalogs[defaultLang] ?? [:]
        var text = table[key] ?? catalogs[defaultLang]?[key] ?? key
        for (k, v) in args {
            text = text.replacingOccurrences(of: "{\(k)}", with: v)
        }
        return text
    }

    // 语言协商：I18N_FORCE_LANG 锁定 > 关闭时用 default > Accept-Language 首选
    static func resolveLang(_ acceptLanguage: String?) -> String {
        if let forced = Env.shared.i18nForceLang, !forced.isEmpty { return forced }
        if !Env.shared.i18nEnabled { return Env.shared.i18nDefaultLang }
        guard let header = acceptLanguage, !header.isEmpty else { return Env.shared.i18nDefaultLang }
        // 取首选 tag，匹配 catalog；命中 zh* → zh-CN，en* → en-US
        let first = header.split(separator: ",").first.map { String($0.split(separator: ";").first ?? "") } ?? ""
        let lower = first.lowercased()
        if lower.hasPrefix("zh") { return "zh-CN" }
        if lower.hasPrefix("en") { return "en-US" }
        return Env.shared.i18nDefaultLang
    }
}
