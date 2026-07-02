// 社交登录 social 管理端点。逐字对齐 NestJS sys_social.controller.ts
// 公开端点（无 JWT 守卫）：GET /authorize-url、POST /login
// 需登录端点：POST /bind、DELETE /unbind/:type、GET /my-binds
// 客户端配置 CRUD：GET /client/list、/client/:id、POST/PUT /client、DELETE /client/:ids（权限串守卫）
//
// 注：login/bind 依赖标准 OAuth2 授权码换 token + 拉用户信息，需对外 HTTP 客户端。
// server_c 当前无统一 HTTP 封装（无 libcurl），故这两端点暂返 503 占位（见 knownGaps）。
// 路由经 register_social_routes 统一接入 router.c
#include "handlers.h"
#include "common/authz.h"
#include "modules/system/db_social.h"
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

// 取 body 字符串字段（缺失返回 def）
static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

// 取 body 数字字段（缺失返回 def）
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

// URL encode（application/x-www-form-urlencoded，空格→%20，非 unreserved 转 %XX）
static void url_encode(const char *in, char *out, int out_size) {
  static const char *hex = "0123456789ABCDEF";
  int o = 0;
  for (const char *p = in; *p && o < out_size - 4; p++) {
    unsigned char c = (unsigned char)*p;
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out[o++] = (char)c;
    } else {
      out[o++] = '%';
      out[o++] = hex[c >> 4];
      out[o++] = hex[c & 0xF];
    }
  }
  out[o] = '\0';
}

// ========== 公开端点 ==========

// GET /system/social/authorize-url 构建授权跳转地址（对齐 NestJS buildAuthorizeUrl）
static enum MHD_Result do_authorize_url(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *type = qp(conn, "type");
  const char *redirect_uri = qp(conn, "redirectUri");
  const char *state = qp(conn, "state");
  if (!type || !type[0]) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  char client_id[256], authorize_url[512], scope[128];
  if (!db_social_client_authorize_params(type, client_id, sizeof(client_id),
                                         authorize_url, sizeof(authorize_url), scope, sizeof(scope))) {
    return http_send_error(conn, lang, 500, "社交平台未配置或已停用");
  }

  // 拼 query：client_id / redirect_uri / response_type=code / scope / state
  char cid_e[768], ru_e[1536], scope_e[384], state_e[768];
  url_encode(client_id, cid_e, sizeof(cid_e));
  url_encode(redirect_uri ? redirect_uri : "", ru_e, sizeof(ru_e));
  url_encode(scope, scope_e, sizeof(scope_e));
  url_encode(state ? state : "", state_e, sizeof(state_e));

  char url[3200];
  snprintf(url, sizeof(url), "%s?client_id=%s&redirect_uri=%s&response_type=code&scope=%s&state=%s",
           authorize_url, cid_e, ru_e, scope_e, state_e);

  // data 为字符串（对齐 NestJS 返回字符串）
  cJSON *s = cJSON_CreateString(url);
  char *data = cJSON_PrintUnformatted(s);
  cJSON_Delete(s);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// POST /system/social/login 社交登录（OAuth2 换 token，需对外 HTTP；server_c 暂未实现）
static enum MHD_Result do_login(struct MHD_Connection *conn, http_ctx_t *ctx) {
  return http_send_error_status(conn, 503, 503, "社交登录暂未在 C 后端实现（缺对外 HTTP 客户端）");
}

// ========== 需登录端点 ==========

// POST /system/social/bind 绑定（OAuth2 换 token，需对外 HTTP；server_c 暂未实现）
static enum MHD_Result do_bind(struct MHD_Connection *conn, http_ctx_t *ctx) {
  return http_send_error_status(conn, 503, 503, "社交绑定暂未在 C 后端实现（缺对外 HTTP 客户端）");
}

// DELETE /system/social/unbind/:type 解绑
static enum MHD_Result do_unbind(struct MHD_Connection *conn, http_ctx_t *ctx, const char *type) {
  const char *lang = ctx->accept_language;
  db_result_t r = db_social_unbind(ctx->auth_user_id, type);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// GET /system/social/my-binds 我的绑定列表
static enum MHD_Result do_my_binds(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  char *data = db_social_my_binds_json(ctx->auth_user_id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== 客户端配置端点 ==========

static enum MHD_Result do_client_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:social-client:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  int page_num = qp(conn, "pageNum") ? atoi(qp(conn, "pageNum")) : 1;
  int page_size = qp(conn, "pageSize") ? atoi(qp(conn, "pageSize")) : 10;
  char *data = db_social_client_list_json(qp(conn, "name"), qp(conn, "status"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_client_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:social-client:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  char *data = db_social_client_one_json(id);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// 新增/编辑客户端共用体
static enum MHD_Result do_client_save(struct MHD_Connection *conn, http_ctx_t *ctx, bool is_update) {
  const char *lang = ctx->accept_language;
  const char *perm = is_update ? "system:social-client:edit" : "system:social-client:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long id = is_update ? json_num(body, "id", 0) : 0;
  if (is_update && id <= 0) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r;
  if (is_update) {
    r = db_social_client_update(id, json_str(body, "name", ""), json_str(body, "type", ""),
                                json_str(body, "clientId", ""), json_str(body, "clientSecret", ""),
                                json_str(body, "authorizeUrl", ""), json_str(body, "tokenUrl", ""),
                                json_str(body, "userInfoUrl", ""), json_str(body, "scope", ""),
                                json_str(body, "openidField", "id"), json_str(body, "nicknameField", "name"),
                                json_str(body, "avatarField", "avatar_url"), json_str(body, "status", "0"), user_name);
  } else {
    r = db_social_client_add(json_str(body, "name", ""), json_str(body, "type", ""),
                             json_str(body, "clientId", ""), json_str(body, "clientSecret", ""),
                             json_str(body, "authorizeUrl", ""), json_str(body, "tokenUrl", ""),
                             json_str(body, "userInfoUrl", ""), json_str(body, "scope", ""),
                             json_str(body, "openidField", "id"), json_str(body, "nicknameField", "name"),
                             json_str(body, "avatarField", "avatar_url"), json_str(body, "status", "0"), user_name);
  }
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

static enum MHD_Result do_client_delete(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "system:social-client:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_social_client_delete(ids, count);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_social_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/system/social";
  size_t blen = strlen(base);
  int is_social = strcmp(p, base) == 0 || strncmp(p, "/system/social/", 15) == 0;
  if (!is_social) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;
  const char *rest = p + blen;  // "" | "/authorize-url" | "/login" | "/bind" | "/unbind/x" | "/my-binds" | "/client..."

  // 公开端点：无 JWT 守卫
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/authorize-url") == 0) return do_authorize_url(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/login") == 0) return do_login(conn, ctx);

  // 其余端点需登录态：跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  // 绑定 / 我的绑定
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/bind") == 0) return do_bind(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/my-binds") == 0) return do_my_binds(conn, ctx);
  if (strcmp(m, "DELETE") == 0 && strncmp(rest, "/unbind/", 8) == 0) {
    const char *type = rest + 8;
    if (type[0] && !strchr(type, '/')) return do_unbind(conn, ctx, type);
  }

  // 客户端配置
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/client/list") == 0) return do_client_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/client") == 0) return do_client_save(conn, ctx, false);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/client") == 0) return do_client_save(conn, ctx, true);
  if (strncmp(rest, "/client/", 8) == 0) {
    const char *tail = rest + 8;  // ":id" 或 ":ids"
    if (tail[0] && !strchr(tail, '/')) {
      if (strcmp(m, "GET") == 0) return do_client_one(conn, ctx, atol(tail));
      if (strcmp(m, "DELETE") == 0) return do_client_delete(conn, ctx, tail);
    }
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
