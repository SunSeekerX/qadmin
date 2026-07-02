// 统一业务错误码注册表 + i18n catalog — 跨后端共享契约
// 逐字对齐 NestJS server/src/common/i18n/error_code.ts + locales.ts
// errCode = 对外语义码（写入信封 errCode 字段）；catalog key 各语言渲染 msg；status = body code

#pragma once

#include <map>
#include <stdexcept>
#include <string>

#include "common/Env.h"

namespace I18n {

// 错误码定义：catalog key + body code（401=会话失效 HTTP200/body401；403/400 按 HTTP 语义；其余默认 500）
struct BizErrorDef {
  std::string key;
  int status;
};

// 注册表：语义码 → {catalog key, status}（逐字对齐 NestJS bizErrors）
inline const std::map<std::string, BizErrorDef>& registry() {
  static const std::map<std::string, BizErrorDef> kRegistry = {
      // 登录流程（默认 HTTP 200 / body 500）
      {"CAPTCHA_ERROR", {"captcha.error", 500}},
      {"USER_PASSWORD_ERROR", {"user.password_error", 500}},
      {"TENANT_MISSING", {"tenant.missing", 500}},
      // 会话/令牌校验失败（body 401，前端触发重登）
      {"SESSION_EXPIRED", {"common.unauthorized", 401}},
      {"USER_INFO_CHANGED", {"user.info_changed", 401}},
      {"USER_NOT_EXIST", {"user.not_exist_or_deleted", 401}},
      {"USER_DISABLED", {"user.disabled", 401}},
      {"TENANT_CHANGED", {"tenant.changed", 401}},
      // 通用
      {"FORBIDDEN", {"common.forbidden", 403}},
      {"NOT_FOUND", {"common.not_found", 500}},
      {"VALIDATION_FAILED", {"common.validation_failed", 400}},
      // 租户校验
      {"TENANT_NOT_EXIST", {"tenant.not_exist", 403}},
      {"TENANT_DISABLED", {"tenant.disabled", 403}},
      {"TENANT_EXPIRED", {"tenant.expired", 403}},
      // 限流（对齐 NestJS @Throttle → ThrottlerException 429）
      {"TOO_MANY_REQUESTS", {"common.too_many_requests", 429}},
      // 租户域名唯一冲突（应用层预检 + DB uk_website 兜底，对齐 NestJS '该域名已被其他租户绑定，请更换'）
      {"TENANT_WEBSITE_DUP", {"tenant.website_dup", 500}},
  };
  return kRegistry;
}

// catalog：语言 → (catalog key → 文案)，至少 zh-CN + en-US（逐字对齐 NestJS locales.ts）
inline const std::map<std::string, std::map<std::string, std::string>>& catalogs() {
  static const std::map<std::string, std::map<std::string, std::string>> kCatalogs = {
      {"zh-CN",
       {
           {"common.success", "操作成功"},
           {"common.fail", "操作失败"},
           {"common.unauthorized", "登录状态已过期"},
           {"common.forbidden", "暂无权限访问，请联系管理员"},
           {"common.not_found", "请求的资源不存在"},
           {"user.not_exist", "用户不存在"},
           {"user.password_error", "用户名或密码错误"},
           {"user.disabled", "账号已被停用"},
           {"captcha.error", "验证码错误"},
           {"tenant.not_exist", "租户不存在"},
           {"tenant.disabled", "租户【{name}】已被停用"},
           {"tenant.expired", "租户【{name}】已过期"},
           {"tenant.missing", "租户标识缺失，请选择租户后登录"},
           {"tenant.changed", "租户信息已变更，请重新登录"},
           {"user.info_changed", "用户信息已被修改"},
           {"user.not_exist_or_deleted", "用户不存在或已被删除"},
           {"common.validation_failed", "请求参数校验失败"},
           {"common.too_many_requests", "操作过于频繁，请稍后再试"},
           {"tenant.website_dup", "该域名已被其他租户绑定，请更换"},
       }},
      {"en-US",
       {
           {"common.success", "Success"},
           {"common.fail", "Operation failed"},
           {"common.unauthorized", "Login expired"},
           {"common.forbidden", "No permission, please contact admin"},
           {"common.not_found", "Resource not found"},
           {"user.not_exist", "User not found"},
           {"user.password_error", "Wrong username or password"},
           {"user.disabled", "Account disabled"},
           {"captcha.error", "Captcha error"},
           {"tenant.not_exist", "Tenant not found"},
           {"tenant.disabled", "Tenant [{name}] disabled"},
           {"tenant.expired", "Tenant [{name}] expired"},
           {"tenant.missing", "Tenant identifier missing, please select a tenant to log in"},
           {"tenant.changed", "Tenant changed, please log in again"},
           {"user.info_changed", "User info has been changed"},
           {"user.not_exist_or_deleted", "User not found or deleted"},
           {"common.validation_failed", "Validation failed"},
           {"common.too_many_requests", "Too many requests, please try again later"},
           {"tenant.website_dup", "This domain is already bound to another tenant, please change it"},
       }},
  };
  return kCatalogs;
}

// 按语言渲染 catalog key（缺失回退默认语言，再回退 key 本身）
inline std::string t(const std::string& key, const std::string& lang) {
  // 语言开关：禁用协商或强制语言时用固定语言（对齐 NestJS env i18n*）
  std::string useLang = lang;
  const Env& env = Env::get();
  if (!env.i18nForceLang.empty()) useLang = env.i18nForceLang;
  else if (!env.i18nEnabled) useLang = env.i18nDefaultLang;

  const auto& all = catalogs();
  auto langIt = all.find(useLang);
  if (langIt != all.end()) {
    auto kv = langIt->second.find(key);
    if (kv != langIt->second.end()) return kv->second;
  }
  auto defIt = all.find(env.i18nDefaultLang);
  if (defIt != all.end()) {
    auto kv = defIt->second.find(key);
    if (kv != defIt->second.end()) return kv->second;
  }
  return key;
}

}  // namespace I18n

// 业务异常：语义对齐 NestJS ApiException(msg, code, bizCode) / C# ApiException
// - code=500 → HTTP 200, body code=500（业务失败默认）
// - code=401 → HTTP 200, body code=401（会话/权限，前端触发重登）
// - code=403/400 → HTTP=code, body code=code（按 HTTP 语义）
// msg 一律「已渲染好的人话」
class ApiException : public std::runtime_error {
 public:
  int code;         // body.code
  int httpStatus;   // HTTP 响应状态码
  std::string bizCode;  // 对外语义码（序列化到信封 errCode），空=不带

  ApiException(const std::string& msg, int code_ = 500, const std::string& bizCode_ = "")
      : std::runtime_error(msg), code(code_), bizCode(bizCode_) {
    httpStatus = (code_ == 401 || code_ == 500) ? 200 : code_;
  }
};

namespace I18n {

// 抛业务异常：errCode = 对外语义码，msg 按当前请求语言渲染（对齐 NestJS bizError）
inline ApiException bizError(const std::string& code, const std::string& lang) {
  const auto& reg = registry();
  auto it = reg.find(code);
  if (it == reg.end()) throw std::runtime_error("未注册的业务错误码: " + code);
  return ApiException(t(it->second.key, lang), it->second.status, code);
}

// 带命名参数插值的业务异常（对齐 NestJS bizError('CODE', { name })）
// catalog 文案里的 {key} 占位逐个替换为 params[key]
inline ApiException bizErrorWith(const std::string& code, const std::string& lang,
                                 const std::map<std::string, std::string>& params) {
  const auto& reg = registry();
  auto it = reg.find(code);
  if (it == reg.end()) throw std::runtime_error("未注册的业务错误码: " + code);
  std::string msg = t(it->second.key, lang);
  for (const auto& [k, v] : params) {
    std::string ph = "{" + k + "}";
    size_t pos = 0;
    while ((pos = msg.find(ph, pos)) != std::string::npos) {
      msg.replace(pos, ph.size(), v);
      pos += v.size();
    }
  }
  return ApiException(msg, it->second.status, code);
}

}  // namespace I18n
