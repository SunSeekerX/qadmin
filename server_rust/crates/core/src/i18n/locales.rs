use std::collections::HashMap;
use std::sync::LazyLock;

// i18n 语言目录，与 NestJS server/src/common/i18n/locales.ts 逐字对齐（跨后端契约）
// 新增语言：加一个分支到 build_catalogs；新增文案：各语言都补同一 key

pub const DEFAULT_LANG: &str = "zh-CN";

pub static CATALOGS: LazyLock<HashMap<&'static str, HashMap<&'static str, &'static str>>> =
  LazyLock::new(build_catalogs);

fn build_catalogs() -> HashMap<&'static str, HashMap<&'static str, &'static str>> {
  let mut catalogs = HashMap::new();

  let zh: HashMap<&'static str, &'static str> = [
    ("common.success", "操作成功"),
    ("common.fail", "操作失败"),
    ("common.unauthorized", "登录状态已过期"),
    ("common.forbidden", "暂无权限访问，请联系管理员"),
    ("common.not_found", "请求的资源不存在"),
    ("user.not_exist", "用户不存在"),
    ("user.password_error", "用户名或密码错误"),
    ("user.disabled", "账号已被停用"),
    ("captcha.error", "验证码错误"),
    ("tenant.not_exist", "租户不存在"),
    ("tenant.disabled", "租户【{name}】已被停用"),
    ("tenant.expired", "租户【{name}】已过期"),
    ("tenant.missing", "租户标识缺失，请选择租户后登录"),
    ("tenant.changed", "租户信息已变更，请重新登录"),
    ("user.info_changed", "用户信息已被修改"),
    ("user.not_exist_or_deleted", "用户不存在或已被删除"),
    ("common.validation_failed", "请求参数校验失败"),
    ("validation.isNotEmpty", "{property} 不能为空"),
    ("validation.isString", "{property} 必须是字符串"),
    ("validation.isNumber", "{property} 必须是数字"),
    ("validation.isInt", "{property} 必须是整数"),
    ("validation.isBoolean", "{property} 必须是布尔值"),
    ("validation.isArray", "{property} 必须是数组"),
    ("validation.isObject", "{property} 必须是对象"),
    ("validation.isEmail", "{property} 必须是合法邮箱"),
    ("validation.isEnum", "{property} 取值不在允许范围"),
    ("validation.min", "{property} 小于允许的最小值"),
    ("validation.max", "{property} 超过允许的最大值"),
    ("validation.minLength", "{property} 长度不足"),
    ("validation.maxLength", "{property} 长度超出限制"),
    ("validation.matches", "{property} 格式不正确"),
  ]
  .into_iter()
  .collect();

  let en: HashMap<&'static str, &'static str> = [
    ("common.success", "Success"),
    ("common.fail", "Operation failed"),
    ("common.unauthorized", "Login expired"),
    ("common.forbidden", "No permission, please contact admin"),
    ("common.not_found", "Resource not found"),
    ("user.not_exist", "User not found"),
    ("user.password_error", "Wrong username or password"),
    ("user.disabled", "Account disabled"),
    ("captcha.error", "Captcha error"),
    ("tenant.not_exist", "Tenant not found"),
    ("tenant.disabled", "Tenant [{name}] disabled"),
    ("tenant.expired", "Tenant [{name}] expired"),
    ("tenant.missing", "Tenant identifier missing, please select a tenant to log in"),
    ("tenant.changed", "Tenant changed, please log in again"),
    ("user.info_changed", "User info has been changed"),
    ("user.not_exist_or_deleted", "User not found or deleted"),
    ("common.validation_failed", "Validation failed"),
    ("validation.isNotEmpty", "{property} should not be empty"),
    ("validation.isString", "{property} must be a string"),
    ("validation.isNumber", "{property} must be a number"),
    ("validation.isInt", "{property} must be an integer"),
    ("validation.isBoolean", "{property} must be a boolean"),
    ("validation.isArray", "{property} must be an array"),
    ("validation.isObject", "{property} must be an object"),
    ("validation.isEmail", "{property} must be a valid email"),
    ("validation.isEnum", "{property} is not a valid value"),
    ("validation.min", "{property} is less than the minimum"),
    ("validation.max", "{property} exceeds the maximum"),
    ("validation.minLength", "{property} is too short"),
    ("validation.maxLength", "{property} is too long"),
    ("validation.matches", "{property} format is invalid"),
  ]
  .into_iter()
  .collect();

  catalogs.insert("zh-CN", zh);
  catalogs.insert("en-US", en);
  catalogs
}
