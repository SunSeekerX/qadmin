// i18n 错误码注册表 + catalog 实现，逐字对齐 NestJS error_code.ts + locales.ts
#include "common/i18n_catalog.h"
#include "common/env.h"

#include <cjson/cJSON.h>
#include <string.h>
#include <strings.h>

// 错误码注册表（逐字对齐 NestJS bizErrors）
static const biz_error_def_t ERRORS[] = {
  // 登录流程（默认状态码：body code 500）
  { "CAPTCHA_ERROR",       "captcha.error",               0 },
  { "USER_PASSWORD_ERROR", "user.password_error",         0 },
  { "TENANT_MISSING",      "tenant.missing",              0 },
  // 会话/令牌校验失败（body code 401，前端触发重新登录）
  { "SESSION_EXPIRED",     "common.unauthorized",         401 },
  { "USER_INFO_CHANGED",   "user.info_changed",           401 },
  { "USER_NOT_EXIST",      "user.not_exist_or_deleted",   401 },
  { "USER_DISABLED",       "user.disabled",               401 },
  { "TENANT_CHANGED",      "tenant.changed",              401 },
  // 通用
  { "FORBIDDEN",           "common.forbidden",            403 },
  { "NOT_FOUND",           "common.not_found",            404 },
  { "VALIDATION_FAILED",   "common.validation_failed",    400 },
  // 租户校验
  { "TENANT_NOT_EXIST",    "tenant.not_exist",            403 },
  { "TENANT_DISABLED",     "tenant.disabled",             403 },
  { "TENANT_EXPIRED",      "tenant.expired",              403 },
};
static const int ERRORS_COUNT = sizeof(ERRORS) / sizeof(ERRORS[0]);

const biz_error_def_t *i18n_find_error(const char *err_code) {
  for (int i = 0; i < ERRORS_COUNT; i++) {
    if (strcmp(ERRORS[i].err_code, err_code) == 0) return &ERRORS[i];
  }
  return NULL;
}

// catalog 条目
typedef struct {
  const char *key;
  const char *text;
} catalog_entry_t;

// zh-CN catalog（逐字对齐 locales.ts）
static const catalog_entry_t ZH_CN[] = {
  { "common.success", "操作成功" },
  { "common.fail", "操作失败" },
  { "common.unauthorized", "登录状态已过期" },
  { "common.forbidden", "暂无权限访问，请联系管理员" },
  { "common.not_found", "请求的资源不存在" },
  { "user.not_exist", "用户不存在" },
  { "user.password_error", "用户名或密码错误" },
  { "user.disabled", "账号已被停用" },
  { "captcha.error", "验证码错误" },
  { "tenant.not_exist", "租户不存在" },
  { "tenant.disabled", "租户【{name}】已被停用" },
  { "tenant.expired", "租户【{name}】已过期" },
  { "tenant.missing", "租户标识缺失，请选择租户后登录" },
  { "tenant.changed", "租户信息已变更，请重新登录" },
  { "user.info_changed", "用户信息已被修改" },
  { "user.not_exist_or_deleted", "用户不存在或已被删除" },
  { "common.validation_failed", "请求参数校验失败" },
  // validation.* 校验文案（跨后端 catalog 逐字一致契约，对齐 NestJS locales.ts）
  { "validation.isNotEmpty", "{property} 不能为空" },
  { "validation.isString", "{property} 必须是字符串" },
  { "validation.isNumber", "{property} 必须是数字" },
  { "validation.isInt", "{property} 必须是整数" },
  { "validation.isBoolean", "{property} 必须是布尔值" },
  { "validation.isArray", "{property} 必须是数组" },
  { "validation.isObject", "{property} 必须是对象" },
  { "validation.isEmail", "{property} 必须是合法邮箱" },
  { "validation.isEnum", "{property} 取值不在允许范围" },
  { "validation.min", "{property} 小于允许的最小值" },
  { "validation.max", "{property} 超过允许的最大值" },
  { "validation.minLength", "{property} 长度不足" },
  { "validation.maxLength", "{property} 长度超出限制" },
  { "validation.matches", "{property} 格式不正确" },
};
static const int ZH_CN_COUNT = sizeof(ZH_CN) / sizeof(ZH_CN[0]);

// en-US catalog（逐字对齐 locales.ts）
static const catalog_entry_t EN_US[] = {
  { "common.success", "Success" },
  { "common.fail", "Operation failed" },
  { "common.unauthorized", "Login expired" },
  { "common.forbidden", "No permission, please contact admin" },
  { "common.not_found", "Resource not found" },
  { "user.not_exist", "User not found" },
  { "user.password_error", "Wrong username or password" },
  { "user.disabled", "Account disabled" },
  { "captcha.error", "Captcha error" },
  { "tenant.not_exist", "Tenant not found" },
  { "tenant.disabled", "Tenant [{name}] disabled" },
  { "tenant.expired", "Tenant [{name}] expired" },
  { "tenant.missing", "Tenant identifier missing, please select a tenant to log in" },
  { "tenant.changed", "Tenant changed, please log in again" },
  { "user.info_changed", "User info has been changed" },
  { "user.not_exist_or_deleted", "User not found or deleted" },
  { "common.validation_failed", "Validation failed" },
  // validation.* 校验文案（跨后端 catalog 逐字一致契约，对齐 NestJS locales.ts）
  { "validation.isNotEmpty", "{property} should not be empty" },
  { "validation.isString", "{property} must be a string" },
  { "validation.isNumber", "{property} must be a number" },
  { "validation.isInt", "{property} must be an integer" },
  { "validation.isBoolean", "{property} must be a boolean" },
  { "validation.isArray", "{property} must be an array" },
  { "validation.isObject", "{property} must be an object" },
  { "validation.isEmail", "{property} must be a valid email" },
  { "validation.isEnum", "{property} is not a valid value" },
  { "validation.min", "{property} is less than the minimum" },
  { "validation.max", "{property} exceeds the maximum" },
  { "validation.minLength", "{property} is too short" },
  { "validation.maxLength", "{property} is too long" },
  { "validation.matches", "{property} format is invalid" },
};
static const int EN_US_COUNT = sizeof(EN_US) / sizeof(EN_US[0]);

static const char *lookup(const catalog_entry_t *cat, int count, const char *key) {
  for (int i = 0; i < count; i++) {
    if (strcmp(cat[i].key, key) == 0) return cat[i].text;
  }
  return NULL;
}

const char *i18n_t(const char *lang, const char *catalog_key) {
  const char *text = NULL;
  if (lang && strcmp(lang, "en-US") == 0) {
    text = lookup(EN_US, EN_US_COUNT, catalog_key);
  } else {
    text = lookup(ZH_CN, ZH_CN_COUNT, catalog_key);
  }
  // 找不到翻译原样返回 key（对齐 NestJS t() 回退）
  return text ? text : catalog_key;
}

const char *i18n_negotiate(const char *accept_language) {
  // 强制锁定优先
  if (g_env.i18n_force_lang && g_env.i18n_force_lang[0]) return g_env.i18n_force_lang;
  // 关闭协商则用默认语言
  if (!g_env.i18n_enabled) return g_env.i18n_default_lang;
  // 协商：Accept-Language 含 en 走 en-US，否则 zh-CN
  if (accept_language && strncasecmp(accept_language, "en", 2) == 0) return "en-US";
  if (accept_language && strstr(accept_language, "en-US")) return "en-US";
  return g_env.i18n_default_lang;
}

// 支持的语言列表（对齐 NestJS supportedLangs = Object.keys(catalogs)）
char *i18n_supported_langs_json(void) {
  cJSON *arr = cJSON_CreateArray();
  cJSON_AddItemToArray(arr, cJSON_CreateString("zh-CN"));
  cJSON_AddItemToArray(arr, cJSON_CreateString("en-US"));
  char *s = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return s;
}

// 某语言完整文案包（对齐 NestJS getCatalog；缺失语言回退默认）
char *i18n_catalog_json(const char *lang) {
  const catalog_entry_t *cat;
  int count;
  if (lang && strcmp(lang, "en-US") == 0) {
    cat = EN_US;
    count = EN_US_COUNT;
  } else {
    cat = ZH_CN;
    count = ZH_CN_COUNT;
  }
  cJSON *obj = cJSON_CreateObject();
  for (int i = 0; i < count; i++) cJSON_AddStringToObject(obj, cat[i].key, cat[i].text);
  char *s = cJSON_PrintUnformatted(obj);
  cJSON_Delete(obj);
  return s;
}
