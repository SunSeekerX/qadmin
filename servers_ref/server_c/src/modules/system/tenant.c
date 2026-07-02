// sys_tenant 租户管理 + sys_tenant_package 租户套餐管理 端点
// 路径/字段/逻辑逐字对齐 NestJS sys_tenant.controller.ts + sys_tenant_package.controller.ts（+ 两个 service）
// 平台级资源：除登录前公开端点外，均需平台超管（auth_tenant_id==0，对齐 PlatformAdminGuard）+ 权限串
// @TenantIgnore：DB 查询不按租户过滤（db_tenant.c 各函数本就平台级）
//
// 路由接入：本文件导出 register_tenant_routes / register_tenant_package_routes(conn, ctx, &matched)，
// 匹配本模块路径则内部跑守卫 + handler 并返回响应、置 *matched=true；主控在 router.c 统一调用。
#include "handlers.h"
#include "common/authz.h"
#include "modules/system/db_tenant.h"
#include "common/db_rbac.h"
#include "common/env.h"
#include "common/http.h"
#include "common/redis.h"
#include "common/redis_keys.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <bcrypt/bcrypt.h>
#include <stdlib.h>
#include <string.h>

// 公开租户注册限流：60 秒内最多 5 次（对齐 NestJS @Throttle({limit:5, ttl:60000})）
#define TENANT_REGISTER_LIMIT 5
#define TENANT_REGISTER_TTL_SEC 60

// 取查询参数（缺失返回 NULL）
static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 取 body 字符串字段（缺失/null 返回 def）
static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

// 取 body 数字字段（支持数字或数字字符串）
static long json_num(cJSON *body, const char *key, long def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsNumber(it)) return (long)it->valuedouble;
  if (cJSON_IsString(it) && it->valuestring) return atol(it->valuestring);
  return def;
}

// 取 body 字符串字段，仅当为非空字符串才返回，否则 NULL（用于可空列 website/expireTime）
static const char *json_str_or_null(cJSON *body, const char *key) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsString(it) && it->valuestring && it->valuestring[0]) return it->valuestring;
  return NULL;
}

// 从 body 取 long 数组到 out（最多 max），返回数量
static int json_long_array(cJSON *body, const char *key, long *out, int max) {
  int n = 0;
  cJSON *arr = cJSON_GetObjectItem(body, key);
  if (cJSON_IsArray(arr)) {
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, arr) {
      if (n >= max) break;
      if (cJSON_IsNumber(item)) out[n++] = (long)item->valuedouble;
      else if (cJSON_IsString(item) && item->valuestring) out[n++] = atol(item->valuestring);
    }
  }
  return n;
}

// 解析逗号分隔 id 串到 out（最多 max），返回数量
static int parse_id_list(const char *s, long *out, int max) {
  int n = 0;
  if (!s) return 0;
  const char *p = s;
  while (*p && n < max) {
    while (*p == ',' || *p == ' ') p++;
    if (!*p) break;
    out[n++] = atol(p);
    while (*p && *p != ',') p++;
  }
  return n;
}

// bcrypt 加密（round 10，对齐 NestJS bcrypt.hashSync(pwd, 10)）。失败 out[0]=0
static void bcrypt_hash(const char *plain, char *out, int out_size) {
  char salt[64], hashed[64];
  out[0] = '\0';
  if (bcrypt_gensalt(10, salt) != 0) return;
  if (bcrypt_hashpw(plain ? plain : "", salt, hashed) != 0) return;
  snprintf(out, out_size, "%s", hashed);
}

static enum MHD_Result tenant_register_throttle(struct MHD_Connection *conn, http_ctx_t *ctx) {
  char key[256];
  long hits = redis_incr(rk_admin_throttle(key, sizeof(key), "tenant_register", ctx->client_ip ? ctx->client_ip : "unknown"));
  if (hits == 1) redis_expire(key, TENANT_REGISTER_TTL_SEC);
  if (hits > TENANT_REGISTER_LIMIT) return http_send_error_status(conn, 429, 429, "请求过于频繁");
  return MHD_NO;
}

// 平台超管守卫（对齐 PlatformAdminGuard）：仅系统租户(auth_tenant_id==0)可操作。
// 通过返回 NULL；否则返回错误响应已发送标记（调用方据非 NULL 直接 return）
static const char *platform_admin_check(http_ctx_t *ctx) {
  if (ctx->auth_tenant_id != 0) return "NOT_PLATFORM";
  return NULL;
}

// ========================================================================
// 套餐 sys_tenant_package 端点
// ========================================================================

static enum MHD_Result pkg_enabled_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  if (platform_admin_check(ctx)) return http_send_error(conn, lang, 403, "仅平台超级管理员可操作");
  char *data = db_package_enabled_list_json();
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result pkg_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  if (platform_admin_check(ctx)) return http_send_error(conn, lang, 403, "仅平台超级管理员可操作");
  const char *perms[] = { "system:tenant:query" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_package_list_json(q(conn, "name"), q(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result pkg_one(struct MHD_Connection *conn, http_ctx_t *ctx, long package_id) {
  const char *lang = ctx->accept_language;
  if (platform_admin_check(ctx)) return http_send_error(conn, lang, 403, "仅平台超级管理员可操作");
  const char *perms[] = { "system:tenant:query" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char *data = db_package_one_json(package_id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result pkg_add_or_update(struct MHD_Connection *conn, http_ctx_t *ctx, int is_update) {
  const char *lang = ctx->accept_language;
  if (platform_admin_check(ctx)) return http_send_error(conn, lang, 403, "仅平台超级管理员可操作");
  const char *perm = is_update ? "system:tenant:edit" : "system:tenant:add";
  const char *perms[] = { perm };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  long menu_ids[1024];
  int menu_count = json_long_array(body, "menuIds", menu_ids, 1024);
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));

  db_result_t r;
  if (is_update) {
    long package_id = json_num(body, "packageId", 0);
    if (package_id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
    int menu_changed = 0;
    r = db_package_update(package_id, json_str(body, "name", ""), json_str(body, "status", "0"),
                          menu_ids, menu_count, user_name, &menu_changed);
    if (r.ok && menu_changed) db_tenant_on_package_menu_change(package_id, menu_ids, menu_count);
  } else {
    r = db_package_add(json_str(body, "name", ""), json_str(body, "status", "0"), menu_ids, menu_count, user_name);
  }
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result pkg_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  if (platform_admin_check(ctx)) return http_send_error(conn, lang, 403, "仅平台超级管理员可操作");
  const char *perms[] = { "system:tenant:remove" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long package_ids[256];
  int count = parse_id_list(ids_str, package_ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  // 删除前校验无租户在用（对齐 NestJS delete 的 countInUse 守卫）
  for (int i = 0; i < count; i++) {
    long used = db_tenant_count_by_package(package_ids[i]);
    if (used > 0) {
      char msg[128];
      snprintf(msg, sizeof(msg), "套餐【%ld】仍被 %ld 个租户使用，无法删除", package_ids[i], used);
      return http_send_error(conn, lang, 500, msg);
    }
  }
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_package_delete(package_ids, count, user_name);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========================================================================
// 租户 sys_tenant 端点
// ========================================================================

// 公开：启用租户列表（登录下拉）
static enum MHD_Result tenant_simple_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  char *data = db_tenant_simple_list_json();
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// 公开：按域名/名取租户编号（返回 number 或 null 作为 data）
static enum MHD_Result tenant_id_by(struct MHD_Connection *conn, http_ctx_t *ctx, int by_name) {
  const char *lang = ctx->accept_language;
  const char *val = by_name ? q(conn, "name") : q(conn, "website");
  long id = by_name ? db_tenant_id_by_name(val) : db_tenant_id_by_website(val);
  char buf[24];
  if (id < 0) snprintf(buf, sizeof(buf), "null");
  else snprintf(buf, sizeof(buf), "%ld", id);
  return http_send_ok(conn, lang, buf);
}

// 公开：租户自助注册（系统配置开关 + 默认套餐 + 图形验证码）
static enum MHD_Result tenant_register(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  enum MHD_Result limited = tenant_register_throttle(conn, ctx);
  if (limited != MHD_NO) return limited;
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *uuid = json_str(body, "uuid", "");
  const char *code = json_str(body, "code", "");
  const char *name = json_str(body, "name", "");
  const char *username = json_str(body, "username", "");
  const char *password = json_str(body, "password", "");
  if (!uuid[0] || !code[0] || !name[0] || !username[0] || !password[0]) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  }

  // 1. 注册开关
  char enabled[64];
  bool has_enabled = db_sys_config_value("tenant_register_enabled", enabled, sizeof(enabled));
  if (!has_enabled || (strcmp(enabled, "true") != 0 && strcmp(enabled, "1") != 0 && strcmp(enabled, "Y") != 0)) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "租户注册未开放");
  }
  // 2. 图形验证码（uuid + code）
  if (!auth_check_captcha(uuid, code)) {
    cJSON_Delete(body);
    return http_send_biz_error(conn, lang, "CAPTCHA_ERROR");
  }
  // 3. 默认套餐编号
  char pkg_str[64];
  bool has_pkg = db_sys_config_value("tenant_register_package_id", pkg_str, sizeof(pkg_str));
  long package_id = has_pkg ? atol(pkg_str) : 0;
  if (!has_pkg || pkg_str[0] == '\0' || package_id <= 0) {
    cJSON_Delete(body);
    return http_send_error(conn, lang, 500, "租户注册套餐未配置");
  }

  // 4. 校验套餐合法（存在/未停用），取套餐菜单
  long menu_ids[1024];
  int menu_count = 0;
  char reason[16], pkg_name[64];
  if (!db_package_valid(package_id, menu_ids, 1024, &menu_count, reason, pkg_name, sizeof(pkg_name))) {
    cJSON_Delete(body);
    if (strcmp(reason, "DISABLED") == 0) {
      char msg[128]; snprintf(msg, sizeof(msg), "套餐【%s】已被停用", pkg_name);
      return http_send_error(conn, lang, 500, msg);
    }
    return http_send_error(conn, lang, 500, "租户套餐不存在");
  }

  // 5. 建租户（createBy='register'，website/expireTime 注册时为空）
  char hashed[256];
  bcrypt_hash(password, hashed, sizeof(hashed));
  db_result_t r = db_tenant_create(
    name, json_str(body, "contactName", ""), json_str(body, "contactMobile", ""),
    NULL, "0", package_id, NULL, 0,
    username, hashed, "register", menu_ids, menu_count);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result tenant_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  if (platform_admin_check(ctx)) return http_send_error(conn, lang, 403, "仅平台超级管理员可操作");
  const char *perms[] = { "system:tenant:query" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_tenant_list_json(q(conn, "name"), q(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result tenant_one(struct MHD_Connection *conn, http_ctx_t *ctx, long tenant_id) {
  const char *lang = ctx->accept_language;
  if (platform_admin_check(ctx)) return http_send_error(conn, lang, 403, "仅平台超级管理员可操作");
  const char *perms[] = { "system:tenant:query" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char *data = db_tenant_one_json(tenant_id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result tenant_add(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  if (platform_admin_check(ctx)) return http_send_error(conn, lang, 403, "仅平台超级管理员可操作");
  const char *perms[] = { "system:tenant:add" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  long package_id = json_num(body, "packageId", 0);
  // 校验套餐合法（存在/未停用），取套餐菜单
  long menu_ids[1024];
  int menu_count = 0;
  char reason[16], pkg_name[64];
  if (!db_package_valid(package_id, menu_ids, 1024, &menu_count, reason, pkg_name, sizeof(pkg_name))) {
    cJSON_Delete(body);
    if (strcmp(reason, "DISABLED") == 0) {
      char msg[128]; snprintf(msg, sizeof(msg), "套餐【%s】已被停用", pkg_name);
      return http_send_error(conn, lang, 500, msg);
    }
    return http_send_error(conn, lang, 500, "租户套餐不存在");
  }

  char hashed[256];
  bcrypt_hash(json_str(body, "password", ""), hashed, sizeof(hashed));
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_tenant_create(
    json_str(body, "name", ""), json_str(body, "contactName", ""), json_str(body, "contactMobile", ""),
    json_str_or_null(body, "website"), json_str(body, "status", "0"), package_id,
    json_str_or_null(body, "expireTime"), json_num(body, "accountCount", 0),
    json_str(body, "username", ""), hashed, user_name, menu_ids, menu_count);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result tenant_update(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  if (platform_admin_check(ctx)) return http_send_error(conn, lang, 403, "仅平台超级管理员可操作");
  const char *perms[] = { "system:tenant:edit" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  long tenant_id = json_num(body, "tenantId", 0);
  if (tenant_id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  long package_id = json_num(body, "packageId", 0);
  // 校验套餐合法（存在/未停用），取套餐菜单（级联用）
  long menu_ids[1024];
  int menu_count = 0;
  char reason[16], pkg_name[64];
  if (!db_package_valid(package_id, menu_ids, 1024, &menu_count, reason, pkg_name, sizeof(pkg_name))) {
    cJSON_Delete(body);
    if (strcmp(reason, "DISABLED") == 0) {
      char msg[128]; snprintf(msg, sizeof(msg), "套餐【%s】已被停用", pkg_name);
      return http_send_error(conn, lang, 500, msg);
    }
    return http_send_error(conn, lang, 500, "租户套餐不存在");
  }

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  int package_changed = 0, is_system = 0;
  db_result_t r = db_tenant_update(
    tenant_id, json_str(body, "name", ""), json_str(body, "contactName", ""), json_str(body, "contactMobile", ""),
    json_str_or_null(body, "website"), json_str(body, "status", "0"), package_id,
    json_str_or_null(body, "expireTime"), json_num(body, "accountCount", 0), user_name,
    &package_changed, &is_system);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // 套餐变化时级联更新该租户角色权限
  if (package_changed) db_tenant_update_role_menu(tenant_id, menu_ids, menu_count);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result tenant_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  if (platform_admin_check(ctx)) return http_send_error(conn, lang, 403, "仅平台超级管理员可操作");
  const char *perms[] = { "system:tenant:remove" };
  const char *err = authz_require(ctx, perms, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  long tenant_ids[256];
  int count = parse_id_list(ids_str, tenant_ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_tenant_delete(tenant_ids, count, user_name);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========================================================================
// 路由分发（主控在 router.c 调用）
// ========================================================================

// 租户套餐：/system/tenant-package[...]
enum MHD_Result register_tenant_package_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/system/tenant-package";
  size_t blen = strlen(base);
  int is_pkg = strcmp(p, base) == 0 || strncmp(p, "/system/tenant-package/", blen + 1) == 0;
  if (!is_pkg) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 所有套餐端点均需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/list" | "/enabled-list" | "/123" | "/1,2,3"

  if (strcmp(m, "GET") == 0 && strcmp(rest, "/enabled-list") == 0) return pkg_enabled_list(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return pkg_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && rest[0] == '\0') return pkg_add_or_update(conn, ctx, 0);
  if (strcmp(m, "PUT") == 0 && rest[0] == '\0') return pkg_add_or_update(conn, ctx, 1);

  // 参数化 /system/tenant-package/{id}
  if (rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/')) {
    const char *id_str = rest + 1;
    if (strcmp(m, "GET") == 0) return pkg_one(conn, ctx, atol(id_str));
    if (strcmp(m, "DELETE") == 0) return pkg_delete(conn, ctx, id_str);
  }
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

// 租户：/system/tenant[...]（注意需排除 /system/tenant-package，先于本函数注册或路径区分）
enum MHD_Result register_tenant_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/system/tenant";
  size_t blen = strlen(base);
  // 精确匹配 /system/tenant 或 /system/tenant/...，但不吞 /system/tenant-package（由 package 路由处理）
  int is_tenant = strcmp(p, base) == 0 || strncmp(p, "/system/tenant/", blen + 1) == 0;
  if (!is_tenant) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;
  const char *rest = p + blen;  // "" | "/list" | "/simple-list" | "/register" | "/123" | "/1,2,3"

  // 公开端点（无需登录态，对齐 @Public）
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/simple-list") == 0) return tenant_simple_list(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/get-id-by-website") == 0) return tenant_id_by(conn, ctx, 0);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/get-id-by-name") == 0) return tenant_id_by(conn, ctx, 1);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/register") == 0) return tenant_register(conn, ctx);

  // 其余端点需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return tenant_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && rest[0] == '\0') return tenant_add(conn, ctx);
  if (strcmp(m, "PUT") == 0 && rest[0] == '\0') return tenant_update(conn, ctx);

  // 参数化 /system/tenant/{id}
  if (rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/')) {
    const char *id_str = rest + 1;
    if (strcmp(m, "GET") == 0) return tenant_one(conn, ctx, atol(id_str));
    if (strcmp(m, "DELETE") == 0) return tenant_delete(conn, ctx, id_str);
  }
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
