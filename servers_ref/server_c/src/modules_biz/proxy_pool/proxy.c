// 代理池管理端点（CRUD + 分组 + 路由表配置 + init）。逐字对齐 NestJS proxy_pool.controller.ts
// 读端点仅需登录（JWT）；写端点判权限串 biz:proxy:add/edit/remove。
// 写路径落库后 db_proxy_sync_redis() 全量重建路由态（HSET configs/groups + group:members + INCR route:version + PUBLISH）
// 分组写操作（delete proxy/delete group/set groups）抢 qadmin:proxy:group_write_lock(PX10s, compare-and-del 释放)
// 路由经 register_proxy_routes 接入 router.c（签名对齐 register_notify_routes）
//
// 未实现（记 knownGaps，server_c 无对应能力）：压测（SSE）、健康检查实际探测
// （health-check/quality-check/batch-check/health-history）、运行态 per-context 统计。
// 这些端点过守卫后回 503/降级，避免前端 404。
// TLS 指纹配置（/proxy/tls-profiles*）已由 modules_biz/proxy_pool/proxy_tls.c 实现；
// CH 统计（/proxy/stats/* 等）由 modules_biz/proxy_pool/proxy_stats.c 弱依赖 503 降级；
// 两者注册器在 router.c 先于本注册器调用。
#include "handlers.h"
#include "common/authz.h"
#include "modules_biz/proxy_pool/proxy_scope.h"
#include "modules_biz/proxy_pool/db_proxy.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "worker/worker.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

// 取查询参数（缺失返回 NULL）
static const char *qp(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 取 body 字符串字段（缺失/非字符串返回 def）
static const char *json_str(cJSON *body, const char *key, const char *def) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  return (cJSON_IsString(it) && it->valuestring) ? it->valuestring : def;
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

// 取 body 中数字数组到 out（数字/字符串元素都接受），返回数量
static int json_id_array(cJSON *arr, long *out, int max) {
  if (!cJSON_IsArray(arr)) return 0;
  int n = 0;
  cJSON *it = NULL;
  cJSON_ArrayForEach(it, arr) {
    if (n >= max) break;
    if (cJSON_IsNumber(it)) out[n++] = (long)it->valuedouble;
    else if (cJSON_IsString(it) && it->valuestring[0]) out[n++] = atol(it->valuestring);
  }
  return n;
}

// 把 body 中可选 long 字段取出（存在且为数字返回指针 *存到 store，否则返回 NULL）
static long *opt_num(cJSON *body, const char *key, long *store) {
  cJSON *it = cJSON_GetObjectItem(body, key);
  if (cJSON_IsNumber(it)) { *store = (long)it->valuedouble; return store; }
  if (cJSON_IsString(it) && it->valuestring[0]) { *store = atol(it->valuestring); return store; }
  return NULL;
}

// transportConfig 子对象 → 紧凑 JSON 串（malloc，调用方 free）。无/非对象返回 NULL
static char *transport_to_json(cJSON *body) {
  cJSON *tc = cJSON_GetObjectItem(body, "transportConfig");
  if (!cJSON_IsObject(tc)) return NULL;
  return cJSON_PrintUnformatted(tc);
}

// 发送 { id, message } 形态成功响应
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

// 发送 { message } 形态成功响应
static enum MHD_Result send_message(struct MHD_Connection *conn, const char *lang, const char *message) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "message", message);
  char *data = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// 分组写锁：抢 qadmin:proxy:group_write_lock(PX10s)，token=workerId:ms，compare-and-del 释放
// 拿不到返回 false（调用方回错误）；out_token 写回释放用 token
static bool group_write_lock(char *out_token, int size) {
  snprintf(out_token, size, "%s:%ld", worker_id(), (long)time(NULL) * 1000);
  return redis_set_px_nx(RK_PROXY_GROUP_WRITE_LOCK, out_token, RK_PROXY_GROUP_WRITE_LOCK_TTL_MS);
}
static void group_write_unlock(const char *token) {
  redis_release_lock(RK_PROXY_GROUP_WRITE_LOCK, token);
}

// ========== 读端点 ==========

static enum MHD_Result do_init(struct MHD_Connection *conn, http_ctx_t *ctx) {
  char *data = db_proxy_init_json(proxy_tenant(ctx));
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *page_num_s = qp(conn, "pageNum");
  const char *page_size_s = qp(conn, "pageSize");
  int page_num = page_num_s ? atoi(page_num_s) : 0;
  int page_size = page_size_s ? atoi(page_size_s) : 0;
  char *data = db_proxy_list_json(proxy_tenant(ctx), qp(conn, "name"), qp(conn, "status"), qp(conn, "isHealthy"), page_num, page_size);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_get_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  char *data = db_proxy_one_json(proxy_tenant(ctx), id);
  if (!data || strcmp(data, "null") == 0) {
    free(data);
    return http_send_biz_error(conn, ctx->accept_language, "NOT_FOUND");
  }
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

// GET /proxy/route-stats（路由表运行态调试；server_c 仅返回 Redis 版本号 + worker）
static enum MHD_Result do_route_stats(struct MHD_Connection *conn, http_ctx_t *ctx) {
  char *vs = redis_get(RK_PROXY_ROUTE_VERSION);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "workerId", worker_id());
  cJSON_AddNumberToObject(o, "version", vs ? (double)atol(vs) : 0);
  free(vs);
  char *data = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

// ========== 代理 CRUD ==========

static enum MHD_Result do_create(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *name = json_str(body, "name", "");
  const char *url = json_str(body, "url", "");
  if (!name[0] || !url[0]) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }

  long bw_s, ti_s, bp_s, ewd_s;
  long *bw = opt_num(body, "baseWeight", &bw_s);
  long *ti = opt_num(body, "tier", &ti_s);
  long *bp = opt_num(body, "backupProxyId", &bp_s);
  long *ewd = opt_num(body, "expiryWarnDays", &ewd_s);
  char *tc_json = transport_to_json(body);
  const char *expires = json_str(body, "expiresAt", "");
  const char *fb = json_str(body, "fallbackMode", "");

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_proxy_create(proxy_tenant(ctx), name, url, bw, ti, tc_json, expires, fb[0] ? fb : NULL, bp, ewd, user_name);
  if (tc_json) free(tc_json);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  db_proxy_sync_redis();
  return send_created(conn, lang, r.affected, "创建成功");
}

static enum MHD_Result do_update(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  const char *name = cJSON_HasObjectItem(body, "name") ? json_str(body, "name", "") : NULL;
  const char *url = cJSON_HasObjectItem(body, "url") ? json_str(body, "url", "") : NULL;
  long st_s, bw_s, ti_s, bp_s, ewd_s;
  long *st = opt_num(body, "status", &st_s);
  long *bw = opt_num(body, "baseWeight", &bw_s);
  long *ti = opt_num(body, "tier", &ti_s);
  long *ewd = opt_num(body, "expiryWarnDays", &ewd_s);

  bool has_transport = cJSON_HasObjectItem(body, "transportConfig");
  char *tc_json = transport_to_json(body);  // null/非对象 → NULL（has_transport 时表清空）
  bool has_expires = cJSON_HasObjectItem(body, "expiresAt");
  const char *expires = has_expires ? json_str(body, "expiresAt", "") : NULL;
  const char *fb = cJSON_HasObjectItem(body, "fallbackMode") ? json_str(body, "fallbackMode", "") : NULL;
  bool has_backup = cJSON_HasObjectItem(body, "backupProxyId");
  long *bp = opt_num(body, "backupProxyId", &bp_s);  // null 时 NULL → 清除

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_proxy_update(proxy_tenant(ctx), id, name, url, st, bw, ti, has_transport, tc_json,
                                  has_expires, expires, fb, has_backup, bp, ewd, user_name);
  if (tc_json) free(tc_json);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  db_proxy_sync_redis();
  return send_message(conn, lang, "更新成功");
}

static enum MHD_Result do_delete(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char token[128];
  if (!group_write_lock(token, sizeof(token))) return http_send_error(conn, lang, 500, "分组操作正在进行中，请稍后重试");
  db_result_t r = db_proxy_delete(proxy_tenant(ctx), id);
  if (r.ok) db_proxy_sync_redis();
  group_write_unlock(token);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return send_message(conn, lang, "删除成功");
}

static enum MHD_Result do_delete_many(struct MHD_Connection *conn, http_ctx_t *ctx, const char *ids_str) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  long ids[256];
  int count = parse_id_list(ids_str, ids, 256);
  if (count <= 0) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  char token[128];
  if (!group_write_lock(token, sizeof(token))) return http_send_error(conn, lang, 500, "分组操作正在进行中，请稍后重试");
  db_result_t r = db_proxy_delete_many(proxy_tenant(ctx), ids, count);
  if (r.ok) db_proxy_sync_redis();
  group_write_unlock(token);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  char msg[64];
  snprintf(msg, sizeof(msg), "已删除 %d 个代理", count);
  return send_message(conn, lang, msg);
}

// ========== 分组 ==========

static enum MHD_Result do_group_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  char *data = db_proxy_group_list_json(proxy_tenant(ctx));
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_group_create(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *name = json_str(body, "name", "");
  if (!name[0]) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  const char *desc = cJSON_HasObjectItem(body, "description") ? json_str(body, "description", "") : NULL;
  long st_s, so_s;
  long *st = opt_num(body, "status", &st_s);
  long *so = opt_num(body, "sort", &so_s);
  char *tc_json = transport_to_json(body);

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_proxy_group_create(proxy_tenant(ctx), name, desc, st, so, tc_json, user_name);
  if (tc_json) free(tc_json);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  db_proxy_sync_redis();
  return send_created(conn, lang, r.affected, "创建成功");
}

static enum MHD_Result do_group_update(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *name = cJSON_HasObjectItem(body, "name") ? json_str(body, "name", "") : NULL;
  const char *desc = cJSON_HasObjectItem(body, "description") ? json_str(body, "description", "") : NULL;
  long st_s, so_s;
  long *st = opt_num(body, "status", &st_s);
  long *so = opt_num(body, "sort", &so_s);
  bool has_transport = cJSON_HasObjectItem(body, "transportConfig");
  char *tc_json = transport_to_json(body);

  char user_name[64];
  authz_current_user_name(ctx, user_name, sizeof(user_name));
  db_result_t r = db_proxy_group_update(proxy_tenant(ctx), id, name, desc, st, so, has_transport, tc_json, user_name);
  if (tc_json) free(tc_json);
  cJSON_Delete(body);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  db_proxy_sync_redis();
  return send_message(conn, lang, "更新成功");
}

static enum MHD_Result do_group_delete(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char token[128];
  if (!group_write_lock(token, sizeof(token))) return http_send_error(conn, lang, 500, "分组操作正在进行中，请稍后重试");
  db_result_t r = db_proxy_group_delete(proxy_tenant(ctx), id);
  if (r.ok) db_proxy_sync_redis();
  group_write_unlock(token);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return send_message(conn, lang, "删除成功");
}

// POST /proxy/groups/batch（批量取代理分组）
static enum MHD_Result do_groups_batch(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long ids[512];
  int count = json_id_array(cJSON_GetObjectItem(body, "proxyIds"), ids, 512);
  cJSON_Delete(body);
  char *data = db_proxy_groups_batch_json(proxy_tenant(ctx), ids, count);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /proxy/:id/groups
static enum MHD_Result do_get_proxy_groups(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  char *ids = db_proxy_group_ids_json(proxy_tenant(ctx), id);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddItemToObject(o, "groupIds", ids ? cJSON_Parse(ids) : cJSON_CreateArray());
  free(ids);
  char *data = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

// PUT /proxy/:id/groups
static enum MHD_Result do_set_proxy_groups(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  long gids[256];
  int count = json_id_array(cJSON_GetObjectItem(body, "groupIds"), gids, 256);
  cJSON_Delete(body);

  char token[128];
  if (!group_write_lock(token, sizeof(token))) return http_send_error(conn, lang, 500, "分组操作正在进行中，请稍后重试");
  db_result_t r = db_proxy_set_groups(proxy_tenant(ctx), id, gids, count);
  if (r.ok) db_proxy_sync_redis();
  group_write_unlock(token);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return send_message(conn, lang, "设置成功");
}

// ========== 配置（传输层 / 健康检查）==========

static enum MHD_Result do_get_transport(struct MHD_Connection *conn, http_ctx_t *ctx) {
  char *data = db_proxy_transport_config_json(proxy_tenant(ctx));
  enum MHD_Result ret = http_send_ok(conn, ctx->accept_language, data);
  free(data);
  return ret;
}

static enum MHD_Result do_update_transport(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  // body 是部分传输配置：合并到现有配置 + 剔除 null 字段（对齐 NestJS updateTransportConfig）
  cJSON *patch = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  if (!cJSON_IsObject(patch)) { if (patch) cJSON_Delete(patch); return http_send_biz_error(conn, lang, "VALIDATION_FAILED"); }
  // 现有配置（无则 {}）
  char *cur = db_proxy_transport_config_json(proxy_tenant(ctx));
  cJSON *merged = cur ? cJSON_Parse(cur) : NULL;
  free(cur);
  if (!cJSON_IsObject(merged)) { if (merged) cJSON_Delete(merged); merged = cJSON_CreateObject(); }
  // patch 覆盖：值为 null → 删除该字段；否则替换/新增
  cJSON *it = NULL;
  cJSON_ArrayForEach(it, patch) {
    if (!it->string) continue;
    cJSON_DeleteItemFromObject(merged, it->string);
    if (!cJSON_IsNull(it)) cJSON_AddItemToObject(merged, it->string, cJSON_Duplicate(it, 1));
  }
  cJSON_Delete(patch);
  char *json = cJSON_PrintUnformatted(merged);
  cJSON_Delete(merged);
  db_result_t r = db_proxy_transport_config_update(proxy_tenant(ctx), json);
  free(json);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  // 配置变更广播：让各后端 reload 全局 transport
  redis_incr(RK_PROXY_ROUTE_VERSION);
  char *vs = redis_get(RK_PROXY_ROUTE_VERSION);
  redis_publish(RK_PROXY_CONFIG_CHANGED_CHANNEL, vs ? vs : "0");
  free(vs);
  char *data = db_proxy_transport_config_json(proxy_tenant(ctx));
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

static enum MHD_Result do_unsupported(struct MHD_Connection *conn, http_ctx_t *ctx) {
  return http_send_error_status(conn, 503, 503, "该功能在 C 后端暂不支持");
}

// 批量导入 URL 校验（手工实现 NestJS urlPattern 等价语义，避免引入 regex 依赖）
//   /^(https?|socks5\+tls|socks5h|socks5):\/\/([^:@]+:[^:@]+@)?[^:/?#]+:\d+$/i
// scheme(大小写不敏感) + :// + 可选 userinfo(user:pass@，user/pass 不含 :@) + host(不含 :/?#) + :port(纯数字)
static bool valid_proxy_url(const char *s) {
  if (!s || !s[0]) return false;
  static const char *schemes[] = { "https", "http", "socks5+tls", "socks5h", "socks5" };
  const char *rest = NULL;
  for (size_t i = 0; i < sizeof(schemes) / sizeof(schemes[0]); i++) {
    size_t n = strlen(schemes[i]);
    if (strncasecmp(s, schemes[i], n) == 0 && strncmp(s + n, "://", 3) == 0) { rest = s + n + 3; break; }
  }
  if (!rest) return false;
  // 可选 userinfo：含 '@' 时 '@' 前须是 user:pass（user/pass 不含 ':'/'@'，各非空）
  const char *at = strchr(rest, '@');
  const char *hostpart = rest;
  if (at) {
    const char *colon = NULL;
    for (const char *p = rest; p < at; p++) {
      if (*p == '@') return false;
      if (*p == ':') { if (colon) return false; colon = p; }
    }
    if (!colon || colon == rest || colon + 1 == at) return false;  // user/pass 各非空
    hostpart = at + 1;
  }
  // host：非空，到 ':' 前不含 '/'、'?'、'#'、':'、'@'
  const char *port = strchr(hostpart, ':');
  if (!port || port == hostpart) return false;
  for (const char *p = hostpart; p < port; p++)
    if (*p == '/' || *p == '?' || *p == '#' || *p == '@') return false;
  // port：纯数字且非空，到串尾
  if (!port[1]) return false;
  for (const char *p = port + 1; *p; p++) if (*p < '0' || *p > '9') return false;
  return true;
}

// POST /proxy/batch —— 批量导入代理（对齐 NestJS createMany）
// body: { items: [{ name, url }, ...] }；校验 URL，合法的批量落库，返回 {message,created,failed,createdIds,errors}
static enum MHD_Result do_create_many(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:add";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = ctx->body ? cJSON_Parse(ctx->body) : NULL;
  cJSON *items = body ? cJSON_GetObjectItem(body, "items") : NULL;
  if (!cJSON_IsArray(items)) {
    if (body) cJSON_Delete(body);
    // 空/非数组：对齐 NestJS 返回全零结果
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "message", "已创建 0 个代理");
    cJSON_AddNumberToObject(o, "created", 0);
    cJSON_AddNumberToObject(o, "failed", 0);
    cJSON_AddItemToObject(o, "createdIds", cJSON_CreateArray());
    cJSON_AddItemToObject(o, "errors", cJSON_CreateArray());
    char *data = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    enum MHD_Result ret = http_send_ok(conn, lang, data);
    free(data);
    return ret;
  }

  int total = cJSON_GetArraySize(items);
  cJSON *errors = cJSON_CreateArray();
  // 合法项的 name/url 指针数组（指向 body 内字符串，body 释放前用完）
  const char **names = total > 0 ? calloc(total, sizeof(char *)) : NULL;
  const char **urls = total > 0 ? calloc(total, sizeof(char *)) : NULL;
  int valid_count = 0;
  for (int i = 0; i < total; i++) {
    cJSON *item = cJSON_GetArrayItem(items, i);
    const char *url = json_str(item, "url", "");
    // 与 NestJS 一致：trim 后判空 → 格式校验
    while (*url == ' ' || *url == '\t' || *url == '\n' || *url == '\r') url++;
    if (!url[0]) {
      cJSON *e = cJSON_CreateObject();
      cJSON_AddNumberToObject(e, "index", i);
      cJSON *rawurl = cJSON_GetObjectItem(item, "url");
      cJSON_AddItemToObject(e, "url", rawurl ? cJSON_Duplicate(rawurl, 1) : cJSON_CreateString(""));
      cJSON_AddStringToObject(e, "reason", "URL 为空");
      cJSON_AddItemToArray(errors, e);
    } else if (!valid_proxy_url(url)) {
      cJSON *e = cJSON_CreateObject();
      cJSON_AddNumberToObject(e, "index", i);
      cJSON_AddStringToObject(e, "url", url);
      cJSON_AddStringToObject(e, "reason", "URL 格式错误，需要 protocol://host:port");
      cJSON_AddItemToArray(errors, e);
    } else {
      names[valid_count] = json_str(item, "name", "");
      urls[valid_count] = url;
      valid_count++;
    }
  }

  int failed = cJSON_GetArraySize(errors);
  cJSON *created_ids = cJSON_CreateArray();
  int created = 0;
  if (valid_count > 0) {
    long *ids = calloc(valid_count, sizeof(long));
    db_result_t r = db_proxy_create_many(proxy_tenant(ctx), names, urls, valid_count, ids);
    if (!r.ok) {
      free(ids); free(names); free(urls);
      cJSON_Delete(errors); cJSON_Delete(created_ids); cJSON_Delete(body);
      return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
    }
    created = valid_count;
    for (int i = 0; i < valid_count; i++) cJSON_AddItemToArray(created_ids, cJSON_CreateNumber((double)ids[i]));
    free(ids);
    db_proxy_sync_redis();
  }
  free(names); free(urls);
  cJSON_Delete(body);

  cJSON *o = cJSON_CreateObject();
  char msg[64];
  if (failed) snprintf(msg, sizeof(msg), "已创建 %d 个，失败 %d 个", created, failed);
  else snprintf(msg, sizeof(msg), "已创建 %d 个代理", created);
  cJSON_AddStringToObject(o, "message", msg);
  cJSON_AddNumberToObject(o, "created", created);
  cJSON_AddNumberToObject(o, "failed", failed);
  cJSON_AddItemToObject(o, "createdIds", created_ids);
  cJSON_AddItemToObject(o, "errors", errors);
  char *data = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== 路由分发 ==========

enum MHD_Result register_proxy_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  int is_proxy = strcmp(p, "/proxy") == 0 || strncmp(p, "/proxy/", 7) == 0;
  if (!is_proxy) return MHD_NO;
  *matched = true;
  const char *lang = ctx->accept_language;

  // 全部端点需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + 6;  // "" | "/init" | "/list" | "/123" | "/group/list" | ...

  // ---- 固定路径（必须在 :id 通配之前）----
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/init") == 0) return do_init(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_list(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/route-stats") == 0) return do_route_stats(conn, ctx);

  // 分组
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/group/list") == 0) return do_group_list(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/group") == 0) return do_group_create(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/groups/batch") == 0) return do_groups_batch(conn, ctx);
  if (strncmp(rest, "/group/", 7) == 0) {
    const char *id_str = rest + 7;
    if (id_str[0] && !strchr(id_str, '/')) {
      if (strcmp(m, "PUT") == 0) return do_group_update(conn, ctx, atol(id_str));
      if (strcmp(m, "DELETE") == 0) return do_group_delete(conn, ctx, atol(id_str));
    }
  }

  // 配置（健康检查配置 GET/PUT 由 register_proxy_health_routes 认领，router 先调它，不在此分发）
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/config/transport") == 0) return do_get_transport(conn, ctx);
  if (strcmp(m, "PUT") == 0 && strcmp(rest, "/config/transport") == 0) return do_update_transport(conn, ctx);

  // 批量删除（固定前缀，必须在 :id 之前）
  if (strcmp(m, "DELETE") == 0 && strncmp(rest, "/batch/", 7) == 0) return do_delete_many(conn, ctx, rest + 7);

  // 批量创建（固定路径，必须在 :id / 根 POST 之前）
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/batch") == 0) return do_create_many(conn, ctx);

  // 未实现固定端点（过守卫后 503，避免前端 404）。健康检查相关端点由 register_proxy_health_routes 认领，
  // TLS 指纹(/tls-profiles*) 由 register_proxy_tls_routes、CH 统计(/stats/*) 由 register_proxy_stats_routes、
  // 压测(/stress-test*) 由 register_proxy_stress_routes 认领（router 先调它们，命中即 matched，不会落到这里）。
  // 剩余 batch-check 仍 503 降级
  if (strcmp(rest, "/batch-check") == 0)
    return do_unsupported(conn, ctx);

  // ---- 代理根 ----
  if (strcmp(m, "POST") == 0 && strcmp(rest, "") == 0) return do_create(conn, ctx);

  // ---- :id 通配路由 ----
  if (rest[0] == '/') {
    const char *seg = rest + 1;            // "123" 或 "123/groups"
    const char *slash = strchr(seg, '/');
    if (!slash) {
      // /proxy/:id
      long id = atol(seg);
      if (id > 0) {
        if (strcmp(m, "GET") == 0) return do_get_one(conn, ctx, id);
        if (strcmp(m, "PUT") == 0) return do_update(conn, ctx, id);
        if (strcmp(m, "DELETE") == 0) return do_delete(conn, ctx, id);
      }
    } else {
      // /proxy/:id/<sub>
      long id = atol(seg);
      const char *sub = slash + 1;
      if (id > 0) {
        if (strcmp(sub, "groups") == 0) {
          if (strcmp(m, "GET") == 0) return do_get_proxy_groups(conn, ctx, id);
          if (strcmp(m, "PUT") == 0) return do_set_proxy_groups(conn, ctx, id);
        }
        // health-check/quality-check/health-history 由 register_proxy_health_routes 认领（router 先调它）
        // context-stats/latency-trend/context-history 由 register_proxy_stats_routes 认领（CH/运行态弱依赖 503，router 先调它）
        // 此处保留 503 兜底仅防注册顺序异常时前端 404
        if (strcmp(sub, "context-stats") == 0 ||
            strcmp(sub, "latency-trend") == 0 || strcmp(sub, "context-history") == 0)
          return do_unsupported(conn, ctx);
      }
    }
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
