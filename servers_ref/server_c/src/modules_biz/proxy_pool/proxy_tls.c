// TLS 指纹配置端点（biz proxy_pool，base=/proxy，与 proxy CRUD/health 共用前缀）
// 逐字对齐 NestJS tls_fingerprint.service.ts/proxy_pool.controller.ts（tls-profiles 段）+ server_go ProxyHandler
//
// 端点（内部跑 auth_guard + biz:proxy:* 权限串；仅认领 /proxy/tls-profiles* 子路径）：
//   GET    /proxy/tls-profiles/list   配置列表（{rows}）                      仅登录
//   GET    /proxy/tls-profiles/:id    配置详情                                仅登录
//   POST   /proxy/tls-profiles        创建（is_builtin=0 status=1 sort=0）    biz:proxy:add
//   PUT    /proxy/tls-profiles/:id    更新                                    biz:proxy:edit
//   DELETE /proxy/tls-profiles/:id    删除（含内置，对齐 NestJS）            biz:proxy:remove
//   POST   /proxy/tls-profiles/test   测试指纹                                biz:proxy:edit
//
// 写路径（create/update/delete）落库后广播变更：INCR qadmin:tls_fp:version + PUBLISH qadmin:tls_fp:changed
//   （跨后端 reload 契约，与 NestJS notifyChanged / Go notifyTlsChanged 逐字一致）
// 非 tls-profiles 子路径返回 *matched=false 让后续注册器接手（router 必须先调本注册器再调 proxy CRUD，
//   否则 proxy CRUD 的 /tls-profiles → 503 兜底会先命中）。
//
// /test 实际探测：server_c 无对外 TLS 客户端（仅链 libcrypto，无 libssl + 无出站 socket 封装），
//   无法真发 TLS 握手，返回占位结果（authorized=false, error="..."），见 knownGaps
#include "handlers.h"
#include "common/authz.h"
#include "modules_biz/proxy_pool/proxy_scope.h"
#include "modules_biz/proxy_pool/db_tls.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 占位测试错误信息（无对外 TLS 客户端）
#define TLS_TEST_PLACEHOLDER_ERR "server_c 无对外 TLS 客户端，指纹测试未实现"

// 取 body 字符串字段（缺失/非字符串返回 def）
static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
}

// 把 body 中可选 long 字段取出（存在且为数字/数字串返回指针存到 store，否则 NULL）
static long *opt_num(cJSON *body, const char *key, long *store) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsNumber(it)) { *store = (long)it->valuedouble; return store; }
  if (cJSON_IsString(it) && it->valuestring[0]) { *store = atol(it->valuestring); return store; }
  return NULL;
}

// alpnProtocols 数组 → 紧凑 JSON 串（malloc，调用方 free）。无/非数组返回 NULL
static char *alpn_to_json(cJSON *body) {
  cJSON *a = cJSON_GetObjectItem(body, "alpnProtocols");
  if (!cJSON_IsArray(a)) return NULL;
  return cJSON_PrintUnformatted(a);
}

// 发送 { id, message }
static enum MHD_Result send_created(struct MHD_Connection *conn, const char *lang, long id, const char *message) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "id", (double)id);
  cJSON_AddStringToObject(o, "message", message);
  char *data = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// 发送 { message }
static enum MHD_Result send_message(struct MHD_Connection *conn, const char *lang, const char *message) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "message", message);
  char *data = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// 写后广播：INCR qadmin:tls_fp:version + PUBLISH qadmin:tls_fp:changed（payload=新版本号）
static void notify_tls_changed(void) {
  long v = redis_incr(RK_TLS_FP_VERSION);
  char vs[32];
  snprintf(vs, sizeof(vs), "%ld", v);
  redis_publish(RK_TLS_FP_CHANGED_CHANNEL, vs);
}

// ========== 端点 ==========

static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  // { rows: [...] }
  char *list = db_tls_list_json(proxy_tenant(ctx));
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, list);
  free(list);
  return ret;
}

static enum MHD_Result do_get_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  char *data = db_tls_one_json(proxy_tenant(ctx), id);
  if (!data || strcmp(data, "null") == 0) {
    free(data);
    return http_send_biz_error(conn, ctx->accept_language, "NOT_FOUND");
  }
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_create(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *name = json_str(body, "name", "");
  if (!name[0]) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }

  const char *desc = cJSON_HasObjectItem(body, "description") ? json_str(body, "description", "") : NULL;
  const char *ciphers = cJSON_HasObjectItem(body, "ciphers") ? json_str(body, "ciphers", "") : NULL;
  const char *ecdh = cJSON_HasObjectItem(body, "ecdhCurve") ? json_str(body, "ecdhCurve", "") : NULL;
  const char *sigalgs = cJSON_HasObjectItem(body, "sigalgs") ? json_str(body, "sigalgs", "") : NULL;
  const char *minv = cJSON_HasObjectItem(body, "minVersion") ? json_str(body, "minVersion", "") : NULL;
  const char *maxv = cJSON_HasObjectItem(body, "maxVersion") ? json_str(body, "maxVersion", "") : NULL;
  char *alpn = alpn_to_json(body);

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_tls_create(proxy_tenant(ctx), name, desc, ciphers, ecdh, sigalgs, alpn, minv, maxv, user_name);
  if (alpn) free(alpn);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  notify_tls_changed();
  return send_created(conn, lang, r.affected, "创建成功");
}

static enum MHD_Result do_update(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  bool has_name = cJSON_HasObjectItem(body, "name");
  bool has_desc = cJSON_HasObjectItem(body, "description");
  bool has_ciphers = cJSON_HasObjectItem(body, "ciphers");
  bool has_ecdh = cJSON_HasObjectItem(body, "ecdhCurve");
  bool has_sigalgs = cJSON_HasObjectItem(body, "sigalgs");
  bool has_min = cJSON_HasObjectItem(body, "minVersion");
  bool has_max = cJSON_HasObjectItem(body, "maxVersion");
  bool has_alpn = cJSON_HasObjectItem(body, "alpnProtocols");
  const char *name = has_name ? json_str(body, "name", "") : NULL;
  const char *desc = has_desc ? json_str(body, "description", "") : NULL;
  const char *ciphers = has_ciphers ? json_str(body, "ciphers", "") : NULL;
  const char *ecdh = has_ecdh ? json_str(body, "ecdhCurve", "") : NULL;
  const char *sigalgs = has_sigalgs ? json_str(body, "sigalgs", "") : NULL;
  const char *minv = has_min ? json_str(body, "minVersion", "") : NULL;
  const char *maxv = has_max ? json_str(body, "maxVersion", "") : NULL;
  char *alpn = has_alpn ? alpn_to_json(body) : NULL;  // has_alpn 且 alpn==NULL → 清空(NULL 列)
  long st_s, so_s;
  long *st = opt_num(body, "status", &st_s);
  long *so = opt_num(body, "sort", &so_s);

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_tls_update(proxy_tenant(ctx), id, has_name, name, has_desc, desc, has_ciphers, ciphers,
                                has_ecdh, ecdh, has_sigalgs, sigalgs, has_alpn, alpn,
                                has_min, minv, has_max, maxv, st, so, user_name);
  if (alpn) free(alpn);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  notify_tls_changed();
  return send_message(conn, lang, "更新成功");
}

static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  // The DB mutation also requires an owned, non-builtin profile.
  char *one = db_tls_one_json(proxy_tenant(ctx), id);
  cJSON *o = cJSON_Parse(one);
  free(one);
  if (!o || cJSON_IsNull(o)) { if (o) cJSON_Delete(o); return http_send_error(conn, lang, 500, "配置不存在"); }
  cJSON_Delete(o);

  db_result_t r = db_tls_delete(proxy_tenant(ctx), id);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  notify_tls_changed();
  return send_message(conn, lang, "删除成功");
}

// POST /proxy/tls-profiles/test —— server_c 无对外 TLS 客户端，占位结果（见 knownGaps）
static enum MHD_Result do_test(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *host = json_str(body, "host", "");
  if (!host[0]) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  cJSON_Delete(body);

  // 占位结果（对齐 NestJS testProfile 返回形态 {protocol,cipher,authorized,error}）
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "protocol", "error");
  cJSON_AddStringToObject(o, "cipher", "error");
  cJSON_AddBoolToObject(o, "authorized", false);
  cJSON_AddStringToObject(o, "error", TLS_TEST_PLACEHOLDER_ERR);
  char *data = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== 路由分发 ==========

enum MHD_Result register_proxy_tls_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  // 仅认领 /proxy/tls-profiles 与 /proxy/tls-profiles/*
  const char *base = "/proxy/tls-profiles";
  size_t blen = strlen(base);
  int is_tls = strcmp(p, base) == 0 || strncmp(p, "/proxy/tls-profiles/", blen + 1) == 0;
  if (!is_tls) return MHD_NO;
  *matched = true;
  const char *lang = ctx->accept_language;

  // 全部端点需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "" | "/list" | "/test" | "/123"

  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "") == 0) return do_create(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/test") == 0) return do_test(conn, ctx);

  // /:id（GET/PUT/DELETE）
  if (rest[0] == '/') {
    const char *id_str = rest + 1;
    if (id_str[0] && !strchr(id_str, '/')) {
      long id = atol(id_str);
      if (id > 0) {
        if (strcmp(m, "GET") == 0) return do_get_one(conn, ctx, id);
        if (strcmp(m, "PUT") == 0) return do_update(conn, ctx, id);
        if (strcmp(m, "DELETE") == 0) return do_delete(conn, ctx, id);
      }
    }
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
