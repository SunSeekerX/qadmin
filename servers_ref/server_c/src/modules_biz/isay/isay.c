// 随言端点（isay）。逐字对齐 NestJS IsayController（路由前缀 /isay）
// /isay/public 公开（无 JWT 守卫，仅 status='0'）；其余端点需登录 + biz:isay:* 权限串
// 路由经 register_isay_routes 统一接入 router.c
// 注意：list 子路径须先于 /:id 通配判定（/isay/list 不能被 :id 吞掉）
#include "handlers.h"
#include "common/authz.h"
#include "modules_biz/isay/db_isay.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 取查询参数（缺失返回 NULL）
static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 取 body 字符串字段（缺失返回 def）
static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

// 取 body 数字字段（缺失返回 def；字符串数字也接受）
static long json_num(cJSON *body, const char *key, long def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsNumber(it)) return (long)it->valuedouble;
  if (cJSON_IsString(it) && it->valuestring[0]) return atol(it->valuestring);
  return def;
}

// 解析逗号分隔 id 串到 out（最多 max），返回数量
static int parse_id_list(const char *s, long *out, int max) {
  int n = 0;
  if (!s) return 0;
  const char *p = s;
  while (*p && n < max) {
    char *end;
    long v = strtol(p, &end, 10);
    if (end == p) break;
    out[n++] = v;
    p = end;
    while (*p == ',') p++;
  }
  return n;
}

// POST /isay 新增
static enum MHD_Result do_add(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:isay:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *content = json_str(body, "content", NULL);
  if (!content || !content[0]) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  char user_name[64]; authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_isay_add(content, json_str(body, "status", "0"), user_name);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// PUT /isay 编辑
static enum MHD_Result do_update(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:isay:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long id = json_num(body, "id", 0);
  if (id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  char user_name[64]; authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_isay_update(id, json_str(body, "content", ""), json_str(body, "status", "0"), user_name);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// GET /isay/list 管理端分页
static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:isay:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 20;
  char *data = db_isay_list_json(q(conn, "status"), q(conn, "keyword"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /isay/:id 单查
static enum MHD_Result do_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:isay:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_isay_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// DELETE /isay/:ids 删除（逗号分隔）
static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:isay:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_isay_delete(ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// GET /isay/public 公开分页（仅 status='0'，无 JWT 守卫）
static enum MHD_Result do_public_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  int page_num = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int page_size = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 20;
  char *data = db_isay_public_list_json(q(conn, "keyword"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

// ========== 路由分发 ==========
enum MHD_Result register_isay_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/isay";
  size_t blen = strlen(base);
  int is_isay = strcmp(p, base) == 0 || strncmp(p, "/isay/", 6) == 0;
  if (!is_isay) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;
  const char *rest = p + blen;  // "" | "/public" | "/list" | "/123" | "/1,2,3"

  // 公开端点：无 JWT 守卫
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/public") == 0) return do_public_list(conn, ctx);

  // 其余端点需登录态：跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (strcmp(m, "POST") == 0 && rest[0] == '\0') return do_add(conn, ctx);
  if (strcmp(m, "PUT") == 0 && rest[0] == '\0') return do_update(conn, ctx);
  // list 须先于 /:id 通配判定
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_list(conn, ctx);

  // 参数化路径 /isay/{id} 或 /isay/{ids}
  if (rest[0] == '/' && rest[1] != '\0' && !strchr(rest + 1, '/')) {
    const char *id_str = rest + 1;
    if (strcmp(m, "GET") == 0) return do_one(conn, ctx, atol(id_str));
    if (strcmp(m, "DELETE") == 0) return do_delete(conn, ctx, id_str);
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
