// 数据库浏览（监控）端点。逐字对齐 NestJS mon_database.controller.ts（/monitor/database/*）
// 全库读（含凭据表）→ 锁 admin 角色（@RequiresRoles('admin')）：本文件内先 auth_guard 注入 user_id，
//   再 dbmon_require_admin 判角色（读 qadmin:admin:role_keys，god-mode 放行）
// 路由经 register_database_routes 统一接入 router.c（主控在 router.c 调用，不直接改 router.c）
#include "handlers.h"
#include "common/authz.h"
#include "modules/monitor/db_database.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 取查询参数（缺失返回 NULL）
static const char *qp(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// admin 角色守卫（对齐 NestJS RequiresRoles('admin')）：
//   读 qadmin:admin:role_keys:{userId}（角色键缓存）+ permissions（god-mode '*:*:*'），
//   含 'admin' 角色或 '*:*:*' 放行。两缓存皆缺 → SESSION_EXPIRED(401)；有缓存但非 admin → FORBIDDEN(403)
// 通过返回 NULL；否则返回 errCode 串（调用方据非 NULL 直接回错误信封）
static const char *dbmon_require_admin(http_ctx_t *ctx) {
  long user_id = ctx->auth_user_id;
  char keybuf[128];

  char *roles_raw = redis_get(rk_admin_role_keys(keybuf, sizeof(keybuf), user_id));
  char *perms_raw = redis_get(rk_admin_permissions(keybuf, sizeof(keybuf), user_id));
  if (!roles_raw && !perms_raw) return "SESSION_EXPIRED"; // 两者皆无才算会话过期

  int is_super = 0;
  if (roles_raw) {
    cJSON *roles = cJSON_Parse(roles_raw);
    if (roles) {
      cJSON *it = NULL;
      cJSON_ArrayForEach(it, roles) {
        if (cJSON_IsString(it) && strcmp(it->valuestring, "admin") == 0) { is_super = 1; break; }
      }
      cJSON_Delete(roles);
    }
  }
  if (!is_super && perms_raw) {
    cJSON *perms = cJSON_Parse(perms_raw);
    if (perms) {
      cJSON *it = NULL;
      cJSON_ArrayForEach(it, perms) {
        if (cJSON_IsString(it) && strcmp(it->valuestring, "*:*:*") == 0) { is_super = 1; break; }
      }
      cJSON_Delete(perms);
    }
  }
  if (roles_raw) free(roles_raw);
  if (perms_raw) free(perms_raw);

  return is_super ? NULL : "FORBIDDEN";
}

// GET /monitor/database/tables
static enum MHD_Result do_tables(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  char *data = db_dbmon_tables_json();
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /monitor/database/columns/:tableName
static enum MHD_Result do_columns(struct MHD_Connection *conn, http_ctx_t *ctx, const char *table_name) {
  const char *lang = ctx->accept_language;
  char *data = db_dbmon_columns_json(table_name);
  if (!data) return http_send_error(conn, lang, 500, "表不存在");
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /monitor/database/indexes/:tableName
static enum MHD_Result do_indexes(struct MHD_Connection *conn, http_ctx_t *ctx, const char *table_name) {
  const char *lang = ctx->accept_language;
  char *data = db_dbmon_indexes_json(table_name);
  if (!data) return http_send_error(conn, lang, 500, "表不存在");
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /monitor/database/data/:tableName
static enum MHD_Result do_data(struct MHD_Connection *conn, http_ctx_t *ctx, const char *table_name) {
  const char *lang = ctx->accept_language;
  int page_num = qp(conn, "pageNum") ? atoi(qp(conn, "pageNum")) : 1;
  int page_size = qp(conn, "pageSize") ? atoi(qp(conn, "pageSize")) : 100;
  char *data = db_dbmon_table_data_json(table_name,
    qp(conn, "filterColumn"), qp(conn, "filterValue"), qp(conn, "filterMode"),
    qp(conn, "orderByColumn"), qp(conn, "isAsc"), page_num, page_size);
  if (!data) return http_send_error(conn, lang, 500, "表不存在");
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /monitor/database/create-sql/:tableName
static enum MHD_Result do_create_sql(struct MHD_Connection *conn, http_ctx_t *ctx, const char *table_name) {
  const char *lang = ctx->accept_language;
  char *data = db_dbmon_create_sql_json(table_name);
  if (!data) return http_send_error(conn, lang, 500, "表不存在");
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_database_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/monitor/database";
  size_t blen = strlen(base);
  int is_db = strcmp(p, base) == 0 || strncmp(p, "/monitor/database/", 18) == 0;
  if (!is_db) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);
  // 再判 admin 角色（全库读须超管）
  const char *aerr = dbmon_require_admin(ctx);
  if (aerr) return http_send_biz_error(conn, lang, aerr);

  const char *rest = p + blen;  // "" | "/tables" | "/columns/xxx" | ...

  if (strcmp(m, "GET") == 0 && strcmp(rest, "/tables") == 0) return do_tables(conn, ctx);
  if (strcmp(m, "GET") == 0 && strncmp(rest, "/columns/", 9) == 0 && rest[9] != '\0')
    return do_columns(conn, ctx, rest + 9);
  if (strcmp(m, "GET") == 0 && strncmp(rest, "/indexes/", 9) == 0 && rest[9] != '\0')
    return do_indexes(conn, ctx, rest + 9);
  if (strcmp(m, "GET") == 0 && strncmp(rest, "/data/", 6) == 0 && rest[6] != '\0')
    return do_data(conn, ctx, rest + 6);
  if (strcmp(m, "GET") == 0 && strncmp(rest, "/create-sql/", 12) == 0 && rest[12] != '\0')
    return do_create_sql(conn, ctx, rest + 12);

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
