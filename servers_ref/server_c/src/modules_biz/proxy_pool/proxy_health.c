// 代理池健康检查端点 + 后台 leader 选举定时线程
// 逐字对齐 NestJS proxy_health.service.ts/proxy_pool.controller.ts + server_go proxy_health_service.go
//
// 端点（内部跑 auth_guard + biz:proxy:* 权限串，base=/proxy；与 CRUD 共用前缀，仅认领健康相关子路径）：
//   POST   /proxy/health-check/all      触发全部启用代理健康检查（抢 leader 锁防重复）  biz:proxy:edit
//   GET    /proxy/config/health-check   获取健康检查配置 {cronEnabled}
//   PUT    /proxy/config/health-check   更新健康检查配置                                 biz:proxy:edit
//   POST   /proxy/:id/health-check      健康检查单个代理                                 biz:proxy:edit
//   POST   /proxy/:id/quality-check     代理质量检测                                     biz:proxy:edit
//   GET    /proxy/:id/health-history    健康检查历史（Redis List）
//   DELETE /proxy/:id/health-history    清除健康检查历史                                 biz:proxy:remove
//
// 后台 cron（独立 60s tick 线程，对齐 NestJS @Cron('0 */2 * * * *') cronCheckAllProxies）：
//   每 2 分钟 tick：cronEnabled 门控 → 抢 qadmin:proxy:health_check_lock（leader 选举，SET NX PX 动态TTL）
//   → checkAllProxies → compare-and-del 释放锁。跨后端互斥：恰好一个后端执行一轮。
//
// 实际可用性探测：server_c 无对外 HTTP 客户端（与 clickhouse 同），无法真发 HTTP 探测代理，
//   健康检查结果为占位（healthy=false, error="server_c 无对外 HTTP 客户端，健康检查未实现"），
//   仍写 health_history List + 走 leader 锁/历史/配置全链路（见 knownGaps）。
#include "handlers.h"
#include "common/authz.h"
#include "modules_biz/proxy_pool/proxy_scope.h"
#include "common/cron_util.h"
#include "modules_biz/proxy_pool/db_proxy_health.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "worker/worker.h"
#include "common/env.h"
#include "common/http.h"
#include "common/log.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// 健康检查超时（毫秒，对齐 NestJS healthCheckTimeout=10000 / Go 10s），leader 锁动态 TTL 估算用
#define HEALTH_CHECK_TIMEOUT_MS 10000
// 并发度（对齐 NestJS concurrency=10 / Go concurrency=10）。server_c 无真实探测，仅用于 TTL 估算
#define HEALTH_CONCURRENCY 10
// 占位探测错误信息（无对外 HTTP 客户端）
#define HEALTH_PLACEHOLDER_ERR "server_c 无对外 HTTP 客户端，健康检查未实现"

static const char *qp(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 脱敏代理 URL（去除凭据），对齐 NestJS maskProxyUrl / Go maskProxyURL。
// 简化：把 "scheme://user:pass@host" 的 user:pass 替换为 ***:***；无凭据原样返回
static void mask_proxy_url(const char *url, char *out, int size) {
  out[0] = '\0';
  if (!url) return;
  const char *scheme_sep = strstr(url, "://");
  const char *at = strchr(url, '@');
  // 凭据段必须在 :// 之后、@ 之前
  if (scheme_sep && at && at > scheme_sep + 3) {
    int prefix_len = (int)(scheme_sep - url) + 3; // 含 "://"
    const char *host = at + 1;
    snprintf(out, size, "%.*s***:***@%s", prefix_len, url, host);
  } else {
    snprintf(out, size, "%s", url);
  }
}

// UTC now ISO8601 "YYYY-MM-DDTHH:MM:SS.000Z"（对齐 NestJS new Date().toISOString() / Go RFC3339）
static void utc_iso(char *out, int size) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%dT%H:%M:%S.000Z", &tmv);
}

// 构造健康检查结果 JSON（占位：healthy=false + error），request 对象含脱敏 proxy。
// 同时作为 health_history List 的条目（lpush 用，含 time 字段）。返回 cJSON*（调用方 Delete）
static cJSON *make_health_result(const char *proxy_url, bool with_time) {
  cJSON *o = cJSON_CreateObject();
  if (with_time) {
    char iso[40];
    utc_iso(iso, sizeof(iso));
    cJSON_AddStringToObject(o, "time", iso);
  }
  cJSON_AddBoolToObject(o, "healthy", false);
  cJSON_AddNumberToObject(o, "latencyMs", 0);
  cJSON_AddStringToObject(o, "error", HEALTH_PLACEHOLDER_ERR);
  char masked[600];
  mask_proxy_url(proxy_url, masked, sizeof(masked));
  cJSON *req = cJSON_CreateObject();
  cJSON_AddStringToObject(req, "url", "https://www.google.com");
  cJSON_AddStringToObject(req, "method", "HEAD");
  cJSON_AddStringToObject(req, "proxy", masked);
  cJSON_AddItemToObject(o, "request", req);
  return o;
}

// 记录健康检查历史到 Redis List（LPUSH + LTRIM 50 + EXPIRE 7d），对齐 NestJS recordHealthCheck / Go recordHealthCheck
static void record_health_check(long proxy_id, const char *proxy_url) {
  char key[128];
  rk_proxy_health_history(key, sizeof(key), proxy_id);
  cJSON *entry = make_health_result(proxy_url, true);
  char *json = cJSON_PrintUnformatted(entry);
  redis_lpush_trim(key, json, RK_PROXY_HEALTH_HISTORY_MAX);
  redis_expire(key, RK_TTL_PROXY_HEALTH_HISTORY);
  free(json);
  cJSON_Delete(entry);
}

// 全量健康检查：遍历启用代理逐个 record_health_check（占位探测）。对齐 NestJS checkAllProxies
static void check_all_proxies(long tenant_id) {
  // 堆分配（每行 ~648B，1024 行约 663KB），避免在 cron/请求线程栈上分配大数组
  proxy_health_row_t *proxies = malloc(sizeof(proxy_health_row_t) * 1024);
  if (!proxies) return;
  int n = db_proxy_health_list_enabled(tenant_id, proxies, 1024);
  if (n <= 0) { free(proxies); return; }
  log_info("proxy-health", "开始健康检查，共 %d 个代理（占位探测，无对外 HTTP 客户端）", n);
  for (int i = 0; i < n; i++) record_health_check(proxies[i].id, proxies[i].url);
  log_info("proxy-health", "健康检查完成: 健康 0, 不健康 %d（占位）", n);
  free(proxies);
}

// 带 leader 锁的全量检查（手动/定时入口共用）。抢到锁返回 true 并同步执行完，未抢到返回 false。
// 对齐 NestJS tryManualCheckAll/cronCheckAllProxies：动态 TTL = ceil(count/concurrency)*timeout + 10s，下限 30s
static bool try_locked_check_all(long tenant_id, const char *source) {
  long count = db_proxy_health_count_enabled(tenant_id);
  long batches = (count + HEALTH_CONCURRENCY - 1) / HEALTH_CONCURRENCY;
  long ttl_ms = batches * HEALTH_CHECK_TIMEOUT_MS + 10000;
  if (ttl_ms < 30000) ttl_ms = 30000;

  // 每次获取使用唯一 token，避免同 worker 旧轮次误删新锁（对齐 NestJS lockToken）
  char token[320];
  snprintf(token, sizeof(token), "%s:%s:%ld", worker_id(), source, (long)time(NULL) * 1000 + (long)(clock() % 1000));

  if (!redis_set_px_nx(RK_PROXY_HEALTH_CHECK_LOCK, token, (int)ttl_ms)) return false;
  check_all_proxies(tenant_id);
  redis_release_lock(RK_PROXY_HEALTH_CHECK_LOCK, token);
  return true;
}

// ========== 端点 ==========

// POST /proxy/health-check/all
static enum MHD_Result do_health_check_all(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  bool started = try_locked_check_all(proxy_tenant(ctx), "manual");
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "started", started);
  cJSON_AddStringToObject(data, "message", started ? "健康检查完成" : "已有健康检查在进行中，请稍后重试");
  char *json = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  cJSON_Delete(data);
  return ret;
}

// GET /proxy/config/health-check
static enum MHD_Result do_get_config(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  bool enabled = db_proxy_health_get_cron_enabled(proxy_tenant(ctx));
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "cronEnabled", enabled);
  char *json = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  cJSON_Delete(data);
  return ret;
}

// PUT /proxy/config/health-check  body {cronEnabled?:bool}
static enum MHD_Result do_put_config(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  // 合并语义：缺省字段保持原值（对齐 NestJS updateConfig merge）
  bool current = db_proxy_health_get_cron_enabled(proxy_tenant(ctx));
  cJSON *body = (ctx->body && ctx->body_len) ? cJSON_Parse(ctx->body) : NULL;
  cJSON *ce = body ? cJSON_GetObjectItem(body, "cronEnabled") : NULL;
  bool next = cJSON_IsBool(ce) ? cJSON_IsTrue(ce) : current;
  if (body) cJSON_Delete(body);

  if (!db_proxy_health_set_cron_enabled(proxy_tenant(ctx), next)) return http_send_error(conn, lang, 500, "更新健康检查配置失败");
  // 配置变更广播（INCR route:version + PUBLISH），对齐 NestJS publishConfigChanged
  long ver = redis_incr(RK_PROXY_ROUTE_VERSION);
  char verbuf[32];
  snprintf(verbuf, sizeof(verbuf), "%ld", ver);
  redis_publish(RK_PROXY_CONFIG_CHANGED_CHANNEL, verbuf);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "cronEnabled", next);
  char *json = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  cJSON_Delete(data);
  return ret;
}

// POST /proxy/:id/health-check
static enum MHD_Result do_health_check_one(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  bool found = false;
  proxy_health_row_t p = db_proxy_health_get(proxy_tenant(ctx), id, &found);
  if (!found) return http_send_biz_error(conn, lang, "NOT_FOUND");

  record_health_check(p.id, p.url);
  cJSON *result = make_health_result(p.url, false);
  char *json = cJSON_PrintUnformatted(result);
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  cJSON_Delete(result);
  return ret;
}

// POST /proxy/:id/quality-check（占位：server_c 无对外 HTTP 客户端，返回 F 级 + 各项 fail）
static enum MHD_Result do_quality_check(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  bool found = false;
  proxy_health_row_t p = db_proxy_health_get(proxy_tenant(ctx), id, &found);
  if (!found) return http_send_biz_error(conn, lang, "NOT_FOUND");

  const char *targets[] = { "base_connectivity", "openai", "anthropic", "gemini", "codex" };
  cJSON *items = cJSON_CreateArray();
  for (int i = 0; i < 5; i++) {
    cJSON *it = cJSON_CreateObject();
    cJSON_AddStringToObject(it, "target", targets[i]);
    cJSON_AddStringToObject(it, "status", "fail");
    cJSON_AddNumberToObject(it, "latencyMs", 0);
    cJSON_AddStringToObject(it, "message", HEALTH_PLACEHOLDER_ERR);
    cJSON_AddItemToArray(items, it);
  }
  cJSON *data = cJSON_CreateObject();
  cJSON_AddNumberToObject(data, "proxyId", (double)id);
  cJSON_AddNumberToObject(data, "score", 0);
  cJSON_AddStringToObject(data, "grade", "F");
  cJSON_AddStringToObject(data, "summary", "通过 0 项，告警 0 项，失败 5 项");
  cJSON_AddStringToObject(data, "exitIp", "");
  cJSON_AddStringToObject(data, "exitRegion", "");
  cJSON_AddNumberToObject(data, "baseLatencyMs", 0);
  cJSON_AddNumberToObject(data, "checkedAt", (double)((long)time(NULL) * 1000));
  cJSON_AddItemToObject(data, "items", items);
  char *json = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  cJSON_Delete(data);
  return ret;
}

// GET /proxy/:id/health-history（Redis List，新→旧），对齐 NestJS getHealthHistory（过滤无 time 的脏条目）
static enum MHD_Result do_get_history(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  bool found = false;
  db_proxy_health_get(proxy_tenant(ctx), id, &found);
  if (!found) return http_send_biz_error(conn, lang, "NOT_FOUND");
  char key[128];
  rk_proxy_health_history(key, sizeof(key), id);
  int n = 0;
  char **list = redis_lrange(key, 0, -1, &n);
  cJSON *arr = cJSON_CreateArray();
  for (int i = 0; i < n; i++) {
    // List 元素是 Redis JSON（系统边界，防损坏）
    cJSON *e = cJSON_Parse(list[i]);
    if (e && cJSON_GetObjectItem(e, "time")) cJSON_AddItemToArray(arr, e);
    else if (e) cJSON_Delete(e);
  }
  if (list) redis_free_array(list, n);
  char *json = cJSON_PrintUnformatted(arr);
  enum MHD_Result ret = http_send_ok(conn, lang, json);
  free(json);
  cJSON_Delete(arr);
  return ret;
}

// DELETE /proxy/:id/health-history
static enum MHD_Result do_clear_history(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  bool found = false;
  db_proxy_health_get(proxy_tenant(ctx), id, &found);
  if (!found) return http_send_biz_error(conn, lang, "NOT_FOUND");
  char key[128];
  rk_proxy_health_history(key, sizeof(key), id);
  redis_del(key);
  return http_send_ok(conn, lang, NULL);
}

// 解析 "/:id/health-history" 这类尾段，提取 id 与子动作。匹配返回 1
static int parse_id_action(const char *rest, long *id, const char *action) {
  // rest 形如 "/123/health-history"
  if (rest[0] != '/') return 0;
  const char *p = rest + 1;
  char *end;
  long v = strtol(p, &end, 10);
  if (end == p || *end != '/') return 0;
  if (strcmp(end, action) != 0) return 0;
  *id = v;
  return 1;
}

// ========== 路由分发 ==========
// base=/proxy，与 proxy CRUD 共用前缀：本注册器仅认领健康相关子路径，其余返回 *matched=false 让 router 继续分发
enum MHD_Result register_proxy_health_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/proxy";
  size_t blen = strlen(base);
  int hit = strncmp(p, "/proxy/", 7) == 0;
  if (!hit) return MHD_NO;

  const char *rest = p + blen; // "/health-check/all" | "/config/health-check" | "/123/health-check" | ...

  // 固定子路径（先于 :id 判定）
  int is_health = 0;
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/health-check/all") == 0) is_health = 1;
  else if (strcmp(rest, "/config/health-check") == 0 && (strcmp(m, "GET") == 0 || strcmp(m, "PUT") == 0)) is_health = 1;
  else {
    long id = 0;
    if ((strcmp(m, "POST") == 0 && (parse_id_action(rest, &id, "/health-check") || parse_id_action(rest, &id, "/quality-check"))) ||
        ((strcmp(m, "GET") == 0 || strcmp(m, "DELETE") == 0) && parse_id_action(rest, &id, "/health-history"))) {
      is_health = 1;
    }
  }
  if (!is_health) return MHD_NO; // 非健康子路径：让 proxy CRUD 注册器接手

  *matched = true;
  const char *lang = ctx->accept_language;
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (strcmp(m, "POST") == 0 && strcmp(rest, "/health-check/all") == 0) return do_health_check_all(conn, ctx);
  if (strcmp(rest, "/config/health-check") == 0) {
    if (strcmp(m, "GET") == 0) return do_get_config(conn, ctx);
    if (strcmp(m, "PUT") == 0) return do_put_config(conn, ctx);
  }
  long id = 0;
  if (strcmp(m, "POST") == 0 && parse_id_action(rest, &id, "/health-check")) return do_health_check_one(conn, ctx, id);
  if (strcmp(m, "POST") == 0 && parse_id_action(rest, &id, "/quality-check")) return do_quality_check(conn, ctx, id);
  if (strcmp(m, "GET") == 0 && parse_id_action(rest, &id, "/health-history")) return do_get_history(conn, ctx, id);
  if (strcmp(m, "DELETE") == 0 && parse_id_action(rest, &id, "/health-history")) return do_clear_history(conn, ctx, id);

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

// ========== 后台 cron 定时线程（leader 选举）==========

static void *proxy_health_cron_loop(void *arg) {
  (void)arg;
  // 对齐分钟边界
  long now = (long)time(NULL);
  int wait = 60 - (int)(now % 60);
  if (wait > 0 && wait < 60) sleep(wait);
  long last_minute = -1;

  // 对齐 NestJS @Cron('0 */2 * * * *')：每 2 分钟（标准 5 段 "*/2 * * * *"）
  const char *expr5 = "*/2 * * * *";

  for (;;) {
    long current_minute = (long)(time(NULL) / 60);
    if (cron_matches_minute(expr5, (time_t)(current_minute * 60 + 59), g_env.biz_timezone) &&
        last_minute != current_minute) {
      last_minute = current_minute;
      // The scheduler selects each owner's enabled proxies with that owner's cron flag.
      try_locked_check_all(-2, "cron");
    }
    sleep(60);
  }
  return NULL;
}

void proxy_health_cron_start(void) {
  pthread_t tid;
  if (pthread_create(&tid, NULL, proxy_health_cron_loop, NULL) == 0) {
    pthread_detach(tid);
    log_info("proxy-health-cron", "代理健康检查定时任务已启动（每 2 分钟，leader 锁互斥）");
  } else {
    log_error("proxy-health-cron", "调度线程创建失败");
  }
}
