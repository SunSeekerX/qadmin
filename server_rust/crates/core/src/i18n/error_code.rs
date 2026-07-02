use super::mod_kernel::t;

// 统一业务错误码注册表，与 NestJS server/src/common/i18n/error_code.ts 逐字对齐（跨后端契约）
// code = 对外语义错误码（写入信封 errCode 字段，语言无关，客户端可 key off）
// key = i18n catalog key（按请求语言渲染 msg）
// status = body code：0=默认(HTTP 200 / body code 500)；401=会话失效；其余按语义

#[derive(Clone, Copy)]
pub struct BizErrorDef {
  pub key: &'static str,
  pub status: i32,
}

// 注册新错误码：加一行，并在 locales.rs 各语言包补齐 key
pub fn biz_error_def(code: &str) -> Option<BizErrorDef> {
  let def = match code {
    // 登录流程（默认 body code 500）
    "CAPTCHA_ERROR" => BizErrorDef { key: "captcha.error", status: 0 },
    "USER_PASSWORD_ERROR" => BizErrorDef { key: "user.password_error", status: 0 },
    "TENANT_MISSING" => BizErrorDef { key: "tenant.missing", status: 0 },
    // 会话/令牌校验失败（body code 401，前端触发重新登录）
    "SESSION_EXPIRED" => BizErrorDef { key: "common.unauthorized", status: 401 },
    "USER_INFO_CHANGED" => BizErrorDef { key: "user.info_changed", status: 401 },
    "USER_NOT_EXIST" => BizErrorDef { key: "user.not_exist_or_deleted", status: 401 },
    "USER_DISABLED" => BizErrorDef { key: "user.disabled", status: 401 },
    "TENANT_CHANGED" => BizErrorDef { key: "tenant.changed", status: 401 },
    // 通用
    "FORBIDDEN" => BizErrorDef { key: "common.forbidden", status: 403 },
    "NOT_FOUND" => BizErrorDef { key: "common.not_found", status: 0 },
    "VALIDATION_FAILED" => BizErrorDef { key: "common.validation_failed", status: 400 },
    // 租户校验（认证链路 valid_tenant：不存在/停用/过期拒绝登录 → 403）
    "TENANT_NOT_EXIST" => BizErrorDef { key: "tenant.not_exist", status: 403 },
    "TENANT_DISABLED" => BizErrorDef { key: "tenant.disabled", status: 403 },
    "TENANT_EXPIRED" => BizErrorDef { key: "tenant.expired", status: 403 },
    _ => return None,
  };
  Some(def)
}

// 抛业务异常：返回 AppError::Biz，渲染延迟到 into_response（已进入 task_local lang 上下文）
// code 必须已注册，否则 panic（开发期暴露漏注册）
pub fn biz(code: &'static str, args: Option<Vec<(&'static str, String)>>) -> crate::error::AppError {
  if biz_error_def(code).is_none() {
    panic!("[i18n] 未注册的错误码: {}", code);
  }
  crate::error::AppError::Biz { code, args }
}

// 渲染已注册错误码的 (http_status, body_code, msg, errCode)，供 AppError::into_response 调用
pub fn render_biz(code: &str, args: Option<&[(&str, String)]>) -> (i32, String) {
  let def = biz_error_def(code).expect("biz code 未注册");
  let msg = t(def.key, args);
  (def.status, msg)
}
