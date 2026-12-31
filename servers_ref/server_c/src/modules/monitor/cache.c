// 缓存监控端点。逐字对齐 NestJS mon_cache.service.ts + mon_cache.controller.ts + mon_cache.constant.ts
// 端点（全部 monitor:cache:* 权限串守卫，内部先跑 auth_guard）：
//   GET    /monitor/cache                          redis 概览（INFO 解析 + dbSize + 命中统计）
//   GET    /monitor/cache/getNames                 缓存分类白名单
//   GET    /monitor/cache/getKeys/{cacheName}      该分类下全部 key（SCAN `${name}:*`，禁 KEYS）
//   GET    /monitor/cache/getValue/{cacheName}/{cacheKey}  按类型取值（string/hash/set）
//   DELETE /monitor/cache/clearCacheName/{cacheName}       清空某分类（边扫边删）
//   DELETE /monitor/cache/clearCacheKey/{cacheKey}         清单个 key
//   DELETE /monitor/cache/clearCacheAll                    清全部白名单分类
//
// 安全边界：cacheName 必须命中白名单，cacheKey 必须落在某白名单前缀下，否则拒绝（FORBIDDEN）。
// 故意排除运行态协同 key（qadmin:workers / qadmin:worker:* / qadmin:lock:* / qadmin:admin:repeat:*）——
// 它们是运行态权威数据不是缓存，清理会破坏多后端协同。clearCacheAll 仅清 admin/captcha/sys 白名单分类。
#include "handlers.h"
#include "common/authz.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 缓存分类白名单（cacheName=key 前缀段，逐字对齐 NestJS cacheList）
// 故意不含 qadmin:workers / qadmin:worker / qadmin:lock / qadmin:admin:repeat（运行态协同 key）
typedef struct {
  const char *name;
  const char *remark;
} cache_cat_t;

static const cache_cat_t CACHE_LIST[] = {
  { "qadmin:captcha", "验证码" },
  { "qadmin:admin:token", "用户Token" },
  { "qadmin:admin:tokens", "用户多会话Token" },
  { "qadmin:admin:version", "Token版本号" },
  { "qadmin:admin:name", "用户名缓存" },
  { "qadmin:admin:nick_name", "昵称缓存" },
  { "qadmin:admin:dept_id", "部门ID缓存" },
  { "qadmin:admin:dept_name", "部门名缓存" },
  { "qadmin:admin:permissions", "用户权限" },
  { "qadmin:admin:role_keys", "角色标识" },
  { "qadmin:admin:roles", "用户角色" },
  { "qadmin:admin:online", "在线用户" },
  { "qadmin:admin:login_attempts", "登录失败计数" },
  { "qadmin:sys:config", "系统配置缓存" },
  { "qadmin:sys:dict", "系统字典缓存" },
};
static const int CACHE_LIST_N = (int)(sizeof(CACHE_LIST) / sizeof(CACHE_LIST[0]));

// cacheName 命中白名单
static bool is_cache_name(const char *cache_name) {
  if (!cache_name) return false;
  for (int i = 0; i < CACHE_LIST_N; i++) {
    if (strcmp(CACHE_LIST[i].name, cache_name) == 0) return true;
  }
  return false;
}

// cacheKey 落在某白名单前缀下（`${name}:` 开头）
static bool is_cache_key(const char *cache_key) {
  if (!cache_key) return false;
  char prefix[128];
  for (int i = 0; i < CACHE_LIST_N; i++) {
    snprintf(prefix, sizeof(prefix), "%s:", CACHE_LIST[i].name);
    if (strncmp(cache_key, prefix, strlen(prefix)) == 0) return true;
  }
  return false;
}

// cacheKey 属于指定 cacheName（`${cacheName}:` 开头）
static bool key_belongs_to_name(const char *cache_name, const char *cache_key) {
  char prefix[128];
  snprintf(prefix, sizeof(prefix), "%s:", cache_name);
  return strncmp(cache_key, prefix, strlen(prefix)) == 0;
}

// INFO 文本 → JSON 对象（跳过 # 注释与空行，按首个冒号分隔）。同时回写 hits/misses
static cJSON *parse_info(const char *info, char *hits_out, int hits_size, char *misses_out, int misses_size) {
  cJSON *obj = cJSON_CreateObject();
  hits_out[0] = '\0';
  misses_out[0] = '\0';
  if (!info) return obj;
  // 复制一份用于 strtok（info 由调用方持有）
  char *copy = strdup(info);
  if (!copy) return obj;
  char *save = NULL;
  for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
    // 去掉行尾 \r
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ')) line[--len] = '\0';
    if (len == 0 || line[0] == '#') continue;
    char *colon = strchr(line, ':');
    if (!colon) continue;
    *colon = '\0';
    const char *k = line;
    const char *v = colon + 1;
    cJSON_AddStringToObject(obj, k, v);
    if (strcmp(k, "keyspace_hits") == 0) snprintf(hits_out, hits_size, "%s", v);
    else if (strcmp(k, "keyspace_misses") == 0) snprintf(misses_out, misses_size, "%s", v);
  }
  free(copy);
  return obj;
}

// GET /monitor/cache redis 概览
static enum MHD_Result do_overview(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:cache:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char *info = redis_info(NULL);
  char hits[32], misses[32];
  cJSON *parsed = parse_info(info, hits, sizeof(hits), misses, sizeof(misses));
  if (info) free(info);
  long db_size = redis_dbsize();

  cJSON *data = cJSON_CreateObject();
  cJSON_AddNumberToObject(data, "dbSize", (double)db_size);
  cJSON *stats = cJSON_CreateArray();
  cJSON *s1 = cJSON_CreateObject();
  cJSON_AddStringToObject(s1, "name", "缓存命中成功");
  cJSON_AddStringToObject(s1, "value", hits[0] ? hits : "0");
  cJSON_AddItemToArray(stats, s1);
  cJSON *s2 = cJSON_CreateObject();
  cJSON_AddStringToObject(s2, "name", "缓存命中失败");
  cJSON_AddStringToObject(s2, "value", misses[0] ? misses : "0");
  cJSON_AddItemToArray(stats, s2);
  cJSON_AddItemToObject(data, "commandStats", stats);
  cJSON_AddItemToObject(data, "info", parsed);

  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// GET /monitor/cache/getNames 缓存分类白名单
static enum MHD_Result do_get_names(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:cache:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *arr = cJSON_CreateArray();
  for (int i = 0; i < CACHE_LIST_N; i++) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "cacheName", CACHE_LIST[i].name);
    cJSON_AddStringToObject(item, "remark", CACHE_LIST[i].remark);
    cJSON_AddItemToArray(arr, item);
  }
  char *djson = cJSON_PrintUnformatted(arr);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(arr);
  return ret;
}

// GET /monitor/cache/getKeys/{cacheName}
static enum MHD_Result do_get_keys(struct MHD_Connection *conn, http_ctx_t *ctx, const char *cache_name) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:cache:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  if (!is_cache_name(cache_name)) return http_send_biz_error(conn, lang, "FORBIDDEN");

  char pattern[160];
  snprintf(pattern, sizeof(pattern), "%s:*", cache_name);
  int n = 0;
  char **keys = redis_scan_keys(pattern, &n);
  cJSON *arr = cJSON_CreateArray();
  for (int i = 0; i < n; i++) cJSON_AddItemToArray(arr, cJSON_CreateString(keys[i]));
  redis_free_array(keys, n);

  char *djson = cJSON_PrintUnformatted(arr);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(arr);
  return ret;
}

// GET /monitor/cache/getValue/{cacheName}/{cacheKey} 按类型取值
static enum MHD_Result do_get_value(struct MHD_Connection *conn, http_ctx_t *ctx,
                                    const char *cache_name, const char *cache_key) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:cache:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  if (!is_cache_name(cache_name) || !is_cache_key(cache_key) ||
      !key_belongs_to_name(cache_name, cache_key)) {
    return http_send_biz_error(conn, lang, "FORBIDDEN");
  }

  cJSON *data = cJSON_CreateObject();
  char *type = redis_type(cache_key);
  if (type && strcmp(type, "hash") == 0) {
    // hash → JSON 串（对齐 NestJS JSON.stringify(hgetall)）
    int n = 0;
    char **kv = redis_hgetall(cache_key, &n);
    cJSON *h = cJSON_CreateObject();
    for (int i = 0; i + 1 < n; i += 2) cJSON_AddStringToObject(h, kv[i], kv[i + 1]);
    redis_free_array(kv, n);
    char *hjson = cJSON_PrintUnformatted(h);
    cJSON_AddStringToObject(data, "cacheValue", hjson ? hjson : "{}");
    free(hjson);
    cJSON_Delete(h);
  } else if (type && strcmp(type, "set") == 0) {
    // set → 数组
    int n = 0;
    char **m = redis_smembers(cache_key, &n);
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < n; i++) cJSON_AddItemToArray(a, cJSON_CreateString(m[i]));
    redis_free_array(m, n);
    cJSON_AddItemToObject(data, "cacheValue", a);
  } else if (type && strcmp(type, "string") == 0) {
    char *v = redis_get(cache_key);
    if (v) { cJSON_AddStringToObject(data, "cacheValue", v); free(v); }
    else cJSON_AddNullToObject(data, "cacheValue");
  } else {
    cJSON_AddNullToObject(data, "cacheValue");
  }
  if (type) free(type);
  cJSON_AddStringToObject(data, "cacheName", cache_name);
  cJSON_AddStringToObject(data, "cacheKey", cache_key);

  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// DELETE /monitor/cache/clearCacheName/{cacheName}
static enum MHD_Result do_clear_name(struct MHD_Connection *conn, http_ctx_t *ctx, const char *cache_name) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:cache:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  if (!is_cache_name(cache_name)) return http_send_biz_error(conn, lang, "FORBIDDEN");
  char pattern[160];
  snprintf(pattern, sizeof(pattern), "%s:*", cache_name);
  redis_scan_del(pattern); // 边扫边删（禁 KEYS）
  return http_send_ok(conn, lang, NULL);
}

// DELETE /monitor/cache/clearCacheKey/{cacheKey}
static enum MHD_Result do_clear_key(struct MHD_Connection *conn, http_ctx_t *ctx, const char *cache_key) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:cache:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  if (!is_cache_key(cache_key)) return http_send_biz_error(conn, lang, "FORBIDDEN");
  redis_del(cache_key);
  return http_send_ok(conn, lang, NULL);
}

// DELETE /monitor/cache/clearCacheAll 仅清白名单分类（排除运行态协同 key）
static enum MHD_Result do_clear_all(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:cache:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char pattern[160];
  for (int i = 0; i < CACHE_LIST_N; i++) {
    snprintf(pattern, sizeof(pattern), "%s:*", CACHE_LIST[i].name);
    redis_scan_del(pattern);
  }
  redis_scan_del(RK_ADMIN_SESSION_TOKEN_PREFIX "*");
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_cache_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/monitor/cache";
  size_t blen = strlen(base);
  int is_cache = strcmp(p, base) == 0 || strncmp(p, "/monitor/cache/", 15) == 0;
  if (!is_cache) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 全部端点需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen; // "" | "/getNames" | "/getKeys/{name}" | ...

  if (strcmp(m, "GET") == 0 && rest[0] == '\0') return do_overview(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/getNames") == 0) return do_get_names(conn, ctx);

  if (strcmp(m, "GET") == 0 && strncmp(rest, "/getKeys/", 9) == 0) {
    return do_get_keys(conn, ctx, rest + 9);
  }
  if (strcmp(m, "GET") == 0 && strncmp(rest, "/getValue/", 10) == 0) {
    // rest = "/getValue/{cacheName}/{cacheKey}"，cacheName 单段（含冒号但无斜杠），cacheKey 为其后整段
    const char *seg = rest + 10;
    const char *slash = strchr(seg, '/');
    if (!slash || !slash[1]) return http_send_biz_error(conn, lang, "FORBIDDEN");
    char cache_name[128];
    size_t nlen = (size_t)(slash - seg);
    if (nlen >= sizeof(cache_name)) return http_send_biz_error(conn, lang, "FORBIDDEN");
    memcpy(cache_name, seg, nlen);
    cache_name[nlen] = '\0';
    return do_get_value(conn, ctx, cache_name, slash + 1);
  }

  if (strcmp(m, "DELETE") == 0 && strcmp(rest, "/clearCacheAll") == 0) return do_clear_all(conn, ctx);
  if (strcmp(m, "DELETE") == 0 && strncmp(rest, "/clearCacheName/", 16) == 0) {
    return do_clear_name(conn, ctx, rest + 16);
  }
  if (strcmp(m, "DELETE") == 0 && strncmp(rest, "/clearCacheKey/", 15) == 0) {
    return do_clear_key(conn, ctx, rest + 15);
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
