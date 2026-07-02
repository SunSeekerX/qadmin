# i18n 语言目录，等价芋道 message_xxx.properties，移植自 NestJS common/i18n/locales.ts + i18n.ts
# 请求级语言上下文用 contextvars 贯穿异步链路（等价 NestJS AsyncLocalStorage），由中间件按 Accept-Language 注入
# t(key, args) 查当前语言 catalog，缺失回退默认语言、再回退内置默认、最后回退 key 本身；支持 {name} 占位
import re
from contextvars import ContextVar

from app.core.config import settings

DEFAULT_LANG = "zh-CN"

# 当前请求语言（中间件 set，端点链路可见）；未设置时回退默认语言
_lang_ctx: ContextVar[str | None] = ContextVar("i18n_lang", default=None)

# {name} 占位匹配（对齐 NestJS t() 的 /\{(\w+)\}/g）
_PLACEHOLDER_RE = re.compile(r"\{(\w+)\}")

# 语言文案目录，逐字对齐 NestJS locales.ts
catalogs: dict[str, dict[str, str]] = {
    "zh-CN": {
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
        "validation.isNotEmpty": "{property} 不能为空",
        "validation.isString": "{property} 必须是字符串",
        "validation.isNumber": "{property} 必须是数字",
        "validation.isInt": "{property} 必须是整数",
        "validation.isBoolean": "{property} 必须是布尔值",
        "validation.isArray": "{property} 必须是数组",
        "validation.isObject": "{property} 必须是对象",
        "validation.isEmail": "{property} 必须是合法邮箱",
        "validation.isEnum": "{property} 取值不在允许范围",
        "validation.min": "{property} 小于允许的最小值",
        "validation.max": "{property} 超过允许的最大值",
        "validation.minLength": "{property} 长度不足",
        "validation.maxLength": "{property} 长度超出限制",
        "validation.matches": "{property} 格式不正确",
    },
    "en-US": {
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
        "validation.isNotEmpty": "{property} should not be empty",
        "validation.isString": "{property} must be a string",
        "validation.isNumber": "{property} must be a number",
        "validation.isInt": "{property} must be an integer",
        "validation.isBoolean": "{property} must be a boolean",
        "validation.isArray": "{property} must be an array",
        "validation.isObject": "{property} must be an object",
        "validation.isEmail": "{property} must be a valid email",
        "validation.isEnum": "{property} is not a valid value",
        "validation.min": "{property} is less than the minimum",
        "validation.max": "{property} exceeds the maximum",
        "validation.minLength": "{property} is too short",
        "validation.maxLength": "{property} is too long",
        "validation.matches": "{property} format is invalid",
    },
}


# 支持的语言列表（对齐 NestJS supportedLangs）
def supported_langs() -> list[str]:
    return list(catalogs.keys())


# 默认/兜底语言：优先 env 配置（i18n_default_lang），回退内置 DEFAULT_LANG（对齐 NestJS defaultLang）
def default_lang() -> str:
    return settings.i18n_default_lang or DEFAULT_LANG


# 取整个语言包，缺失回退默认语言（对齐 NestJS getCatalog，前端 i18n 拉取用）
def get_catalog(lang: str) -> dict[str, str]:
    return catalogs.get(lang) or catalogs.get(default_lang()) or catalogs[DEFAULT_LANG]


# 当前请求语言（中间件注入），未设置回退默认语言（对齐 NestJS getLang）
def get_lang() -> str:
    return _lang_ctx.get() or default_lang()


# 设置当前请求语言上下文，返回 token 供中间件 reset（对齐 NestJS runWithLang）
def set_lang(lang: str):
    return _lang_ctx.set(lang)


def reset_lang(token) -> None:
    _lang_ctx.reset(token)


# 解析 Accept-Language：取首个语言标签，精确命中优先，再按前缀宽松匹配，否则默认（对齐 NestJS parseLang）
def parse_lang(header: str) -> str:
    first = (header.split(",")[0] or "").strip()
    if not first:
        return default_lang()
    if first in catalogs:
        return first
    prefix = first.split("-")[0]
    for lang in catalogs:
        if lang.startswith(prefix):
            return lang
    return default_lang()


# 按 env 协商出本次请求应使用的语言（关闭协商/强制锁定时固定单语言，对齐 NestJS I18nMiddleware）
def negotiate_lang(accept_language: str) -> str:
    if not settings.i18n_enabled or settings.i18n_force_lang:
        return settings.i18n_force_lang or default_lang()
    return parse_lang(accept_language or "")


# 翻译单个 key：按当前语言查目录，缺失回退默认语言、再回退内置默认、最后回退 key 本身；支持 {name} 占位（对齐 NestJS t）
def t(key: str, args: dict | None = None) -> str:
    lang = get_lang()
    text = catalogs.get(lang, {}).get(key) or catalogs.get(default_lang(), {}).get(key) or catalogs[DEFAULT_LANG].get(key) or key
    if not args:
        return text
    return _PLACEHOLDER_RE.sub(lambda m: str(args[m.group(1)]) if m.group(1) in args else m.group(0), text)
