// i18n 错误码注册表 + catalog（跨后端契约，逐字对齐 NestJS error_code.ts / locales.ts）
// errCode = 对外语义码（语言无关）；catalog key 按请求语言渲染 msg；status 决定信封 code
//
// 信封 code 规则（对齐 NestJS ApiException）：
//   status==401 → body code 401（前端触发重登），HTTP 200
//   status 省略(0) → body code 500，HTTP 200
//   403/400 → body code==HTTP status

#ifndef QADMIN_I18N_CATALOG_H
#define QADMIN_I18N_CATALOG_H

// 错误码定义
typedef struct {
  const char *err_code;     // 对外语义码，如 "USER_PASSWORD_ERROR"
  const char *catalog_key;  // i18n key，如 "user.password_error"
  int status;               // 0=默认(code500/HTTP200)，401，403，400
} biz_error_def_t;

// 查注册表，找不到返回 NULL
const biz_error_def_t *i18n_find_error(const char *err_code);

// 按语言渲染 catalog key；lang 为 "zh-CN"/"en-US"，缺失回退默认语言；key 无翻译时原样返回 key
const char *i18n_t(const char *lang, const char *catalog_key);

// 从 Accept-Language 头协商语言，结合 env 的 enabled/force/default 决定最终语言
// 返回 "zh-CN" 或 "en-US"
const char *i18n_negotiate(const char *accept_language);

// 支持的语言列表 JSON 数组串（前端 i18n 拉取），malloc 返回调用方 free
char *i18n_supported_langs_json(void);

// 某语言完整文案包 JSON 对象串（缺失语言回退默认），malloc 返回调用方 free
char *i18n_catalog_json(const char *lang);

#endif
