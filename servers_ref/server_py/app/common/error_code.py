# 统一业务错误码注册表 —— 跨后端共享的对外契约（对齐 NestJS common/i18n/error_code.ts）
# dict key = 对外语义错误码（写入信封 errCode 字段，语言无关，客户端可 key off 它）
# def["key"] = i18n catalog key（按当前请求语言渲染 msg，见 i18n.py）
# def["status"] = 传给 ApiException 的状态码：省略=默认(HTTP 200 / body code 500)；401=会话失效(body code 401，前端触发重新登录)；其余按 HTTP 语义
#
# [人工决策-2026-06-14 18:09:40] i18n 错误码路线对齐 NestJS：信封 errCode=语义码，biz_errors 注册表映射语义码→catalog key+status
from app.common import i18n
from app.core.response import ApiException

# 注册新错误码：加一行，并在 i18n.py 各语言包补齐 def["key"]
biz_errors: dict[str, dict] = {
    # 登录流程（默认状态码：HTTP 200 / body code 500）
    "CAPTCHA_ERROR": {"key": "captcha.error"},
    "USER_PASSWORD_ERROR": {"key": "user.password_error"},
    "TENANT_MISSING": {"key": "tenant.missing"},
    # 会话/令牌校验失败（body code 401，前端触发重新登录）
    "SESSION_EXPIRED": {"key": "common.unauthorized", "status": 401},
    "USER_INFO_CHANGED": {"key": "user.info_changed", "status": 401},
    "USER_NOT_EXIST": {"key": "user.not_exist_or_deleted", "status": 401},
    "USER_DISABLED": {"key": "user.disabled", "status": 401},
    "TENANT_CHANGED": {"key": "tenant.changed", "status": 401},
    # 通用
    "FORBIDDEN": {"key": "common.forbidden", "status": 403},
    "NOT_FOUND": {"key": "common.not_found"},
    "VALIDATION_FAILED": {"key": "common.validation_failed", "status": 400},
    # 租户校验（认证链路 valid_tenant：不存在/停用/过期拒绝登录 → 403）
    "TENANT_NOT_EXIST": {"key": "tenant.not_exist", "status": 403},
    "TENANT_DISABLED": {"key": "tenant.disabled", "status": 403},
    "TENANT_EXPIRED": {"key": "tenant.expired", "status": 403},
}


# 抛业务异常：err_code = 对外语义码，msg 按当前请求语言渲染（对齐 NestJS bizError）
def biz_error(code: str, args: dict | None = None) -> ApiException:
    definition = biz_errors.get(code)
    if definition is None:
        raise ValueError(f"未注册的业务错误码: {code}")
    return ApiException(i18n.t(definition["key"], args), definition.get("status", 500), code)
