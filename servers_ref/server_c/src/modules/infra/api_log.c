// API 访问日志采集 + 查询端点 + 清理 cron（infra/api-log）
// 逐字对齐 NestJS infra/api_log.{interceptor,service,controller}.ts + api_log_cleanup.job.ts
//          及 server_cpp ApiLogCapture.h / ApiLogController.cc
//
// 采集（api_log_capture）：融入既有请求生命周期，不重建中间件——main.c 在 router_dispatch 后调用本函数，
//   读 http_obs_*（线程局部观测的 HTTP 状态/信封 code/msg）落库 api_access_log（+ 真实 HTTP 状态>=500 时 api_error_log）。
//   热路径 fire-and-forget：db_apilog_add_* 内部失败仅打印不阻塞；全过程吞异常（采集绝不影响请求本身）。
//   开关 API_ACCESS_LOG_ENABLE=false 关闭。
// 端点（内部跑 auth_guard + infra:api-* 权限串）：
//   GET    /infra/api-log/access/list           分页查询访问日志
//   GET    /infra/api-log/error/list            分页查询错误日志
//   PUT    /infra/api-log/error/:id/process?status=  更新错误日志处理状态（1已处理 2已忽略）
//   DELETE /infra/api-log/access/clean          清空访问日志
// 清理 cron：apiLogCleanup "0 2 * * *"（业务时区，抢 tracker 锁跨后端互斥）删过期日志
#include "handlers.h"
#include "common/authz.h"
#include "common/cron_util.h"
#include "modules/infra/db_apilog.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/env.h"
#include "common/http.h"
#include "common/time_util.h"
#include "common/log.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <ctype.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define URL_MAX 255
#define UA_MAX 512
#define MSG_MAX 512
#define TEXT_MAX 60000
// tracker 锁 TTL（毫秒，对齐 NestJS JobLockTTL.API_LOG_CLEANUP_MS=300000）
#define APILOG_LOCK_TTL_MS 300000

static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// ========== 采集（热路径，main.c 在分发后调用）==========

// 字段名命中即脱敏（密码/密钥/令牌/盐/凭据等），对齐 NestJS scrubSensitiveData denylist / cpp isSensitiveField
static bool is_sensitive_field(const char *key) {
  static const char *tokens[] = { "pass", "pwd", "secret", "token", "apikey", "accesskey",
                                   "secretkey", "privatekey", "salt", "credential", "authorization" };
  char lower[128];
  int i = 0;
  for (; key[i] && i < (int)sizeof(lower) - 1; i++) lower[i] = (char)tolower((unsigned char)key[i]);
  lower[i] = '\0';
  for (int t = 0; t < (int)(sizeof(tokens) / sizeof(tokens[0])); t++) {
    if (strstr(lower, tokens[t])) return true;
  }
  return false;
}

// 递归脱敏 cJSON：命中 denylist 的字段整值替换为 "***"
static void scrub_inplace(cJSON *node) {
  if (!node) return;
  if (cJSON_IsObject(node)) {
    cJSON *child = node->child;
    while (child) {
      cJSON *next = child->next;
      if (child->string && is_sensitive_field(child->string)) {
        cJSON_ReplaceItemViaPointer(node, child, cJSON_CreateString("***"));
      } else {
        scrub_inplace(child);
      }
      child = next;
    }
  } else if (cJSON_IsArray(node)) {
    cJSON *child = node->child;
    while (child) { scrub_inplace(child); child = child->next; }
  }
}

// 收集 GET 查询参数到 cJSON 对象（用于 requestParams.query）
static enum MHD_Result collect_query(void *cls, enum MHD_ValueKind kind, const char *key, const char *value) {
  (void)kind;
  cJSON *obj = (cJSON *)cls;
  if (key) cJSON_AddStringToObject(obj, key, value ? value : "");
  return MHD_YES;
}

// 按字节截断（列宽足够大，UTF-8 简化处理）
static char *cut_dup(const char *s, size_t max) {
  if (!s) return strdup("");
  size_t len = strlen(s);
  if (len <= max) return strdup(s);
  char *out = malloc(max + 1);
  memcpy(out, s, max);
  out[max] = '\0';
  return out;
}

// 构建 requestParams = JSON({ query, body }) 脱敏后截断
static char *build_params(struct MHD_Connection *conn, const char *body) {
  cJSON *payload = cJSON_CreateObject();
  cJSON *query = cJSON_CreateObject();
  MHD_get_connection_values(conn, MHD_GET_ARGUMENT_KIND, collect_query, query);
  scrub_inplace(query);
  cJSON_AddItemToObject(payload, "query", query);
  // body：JSON 则解析脱敏，非 JSON（multipart/二进制）省略
  if (body && body[0]) {
    cJSON *bjson = cJSON_Parse(body);
    if (bjson) {
      scrub_inplace(bjson);
      cJSON_AddItemToObject(payload, "body", bjson);
    }
  }
  char *raw = cJSON_PrintUnformatted(payload);
  cJSON_Delete(payload);
  char *out = cut_dup(raw, TEXT_MAX);
  free(raw);
  return out;
}

// 由 main.c 在 router_dispatch 后调用。start_ms 为请求开始的单调时钟毫秒
void api_log_capture(struct MHD_Connection *conn, http_ctx_t *ctx, double start_ms) {
  if (!g_env.api_access_log_enable) return;

  int http_status = 200, body_code = 200;
  char msg[MSG_MAX + 8] = "";
  http_obs_get(&http_status, &body_code, msg, sizeof(msg));

  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  double now_ms = ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
  long duration = (long)(now_ms - start_ms);
  if (duration < 0) duration = 0;

  long user_id = ctx->auth_user_id;  // 公开端点未注入则为 0
  char *params = build_params(conn, ctx->body);
  char *url = cut_dup(ctx->path ? ctx->path : "", URL_MAX);
  char *ua = cut_dup(ctx->user_agent ? ctx->user_agent : "", UA_MAX);
  char *msg_cut = cut_dup(msg, MSG_MAX);
  const char *ip = ctx->client_ip ? ctx->client_ip : "";

  db_apilog_add_access(user_id, ctx->method, url, params, ip, ua, http_status, body_code, msg_cut, duration);

  // 仅真实 HTTP 状态 >=500（服务端/未捕获异常）写错误日志；400/401/403 及默认档业务异常(HTTP 200) 属预期不记
  // 对齐 NestJS：access.status>=500 判定（AllExceptionsFilter.errorResult().status 即 HttpException.getStatus()），按 http_obs 真实 HTTP 状态而非信封 body code
  if (http_status >= 500) {
    db_apilog_add_error(user_id, ctx->method, url, params, ip, ua, "HttpError", msg_cut, "");
  }

  free(params); free(url); free(ua); free(msg_cut);
}

// ========== 查询端点 ==========

// GET /infra/api-log/access/list
static enum MHD_Result do_access_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:api-access-log:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int pn = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int ps = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  long user_id = q(conn, "userId") ? atol(q(conn, "userId")) : 0;
  // 业务时区日期范围（前端传 params[beginTime]/params[endTime]，业务时区墙钟串）→ UTC（DB 存 UTC），对齐 NestJS bizDateRangeWhere
  const char *begin_in = q(conn, "params[beginTime]");
  const char *end_in = q(conn, "params[endTime]");
  char lo[20], hi[20];
  const char *begin_use = (begin_in && biz_begin_to_utc(begin_in, g_env.biz_timezone, lo, sizeof(lo))) ? lo : NULL;
  const char *end_use = (end_in && biz_end_inclusive_to_utc(end_in, g_env.biz_timezone, hi, sizeof(hi))) ? hi : NULL;
  char *data = db_apilog_access_list_json(q(conn, "requestUrl"), user_id, begin_use, end_use, pn, ps);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /infra/api-log/error/list
static enum MHD_Result do_error_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:api-error-log:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  int pn = q(conn, "pageNum") ? atoi(q(conn, "pageNum")) : 1;
  int ps = q(conn, "pageSize") ? atoi(q(conn, "pageSize")) : 10;
  char *data = db_apilog_error_list_json(q(conn, "requestUrl"), q(conn, "processStatus"), pn, ps);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// PUT /infra/api-log/error/:id/process?status=
static enum MHD_Result do_error_process(struct MHD_Connection *conn, http_ctx_t *ctx, long id) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:api-error-log:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  const char *status = q(conn, "status");
  if (!status || !status[0]) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  db_result_t r = db_apilog_update_error_process(id, status);
  if (!r.ok) return http_send_error(conn, lang, 500, r.err[0] ? r.err : NULL);
  return http_send_ok(conn, lang, NULL);
}

// DELETE /infra/api-log/access/clean
static enum MHD_Result do_access_clean(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "infra:api-access-log:remove";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);
  db_apilog_clean_access();
  return http_send_ok(conn, lang, NULL);
}

// ========== 路由分发 ==========
enum MHD_Result register_api_log_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/infra/api-log";
  size_t blen = strlen(base);
  int hit = strcmp(p, base) == 0 || strncmp(p, "/infra/api-log/", 15) == 0;
  if (!hit) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;  // "/access/list" | "/error/list" | "/error/123/process" | "/access/clean"
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/access/list") == 0) return do_access_list(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/error/list") == 0) return do_error_list(conn, ctx);
  if (strcmp(m, "DELETE") == 0 && strcmp(rest, "/access/clean") == 0) return do_access_clean(conn, ctx);
  // PUT /error/:id/process
  if (strcmp(m, "PUT") == 0 && strncmp(rest, "/error/", 7) == 0) {
    const char *tail = rest + 7;
    const char *slash = strchr(tail, '/');
    if (slash && strcmp(slash, "/process") == 0) return do_error_process(conn, ctx, atol(tail));
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

// ========== 清理 cron（独立 60s tick 线程，对齐 resource cron）==========

// 当前时间往前 n 天的 UTC 串 "YYYY-MM-DD HH:MM:SS"
static void days_ago_utc(int days, char *out, int size) {
  time_t t = time(NULL) - (time_t)days * 24 * 60 * 60;
  struct tm tmv;
  gmtime_r(&t, &tmv);
  strftime(out, size, "%Y-%m-%d %H:%M:%S", &tmv);
}

// 写 tracker last_runs / failures（对齐 resource cron record_run）
static void record_run(const char *name, time_t started, int run_err) {
  struct tm tmv;
  gmtime_r(&started, &tmv);
  char at[32];
  strftime(at, sizeof(at), "%Y-%m-%dT%H:%M:%S.000Z", &tmv);
  long duration = (long)(time(NULL) - started) * 1000;
  cJSON *lr = cJSON_CreateObject();
  cJSON_AddStringToObject(lr, "at", at);
  cJSON_AddNumberToObject(lr, "durationMs", (double)duration);
  cJSON_AddBoolToObject(lr, "success", run_err == 0);
  if (run_err != 0) cJSON_AddStringToObject(lr, "error", "清理失败");
  char *json = cJSON_PrintUnformatted(lr);
  redis_hset(RK_CRON_TRACKER_LAST_RUNS, name, json);
  free(json);
  cJSON_Delete(lr);
  if (run_err == 0) redis_hset(RK_CRON_TRACKER_FAILURES, name, "0");
  else redis_hincrby(RK_CRON_TRACKER_FAILURES, name, 1);
}

// 执行清理：删过期访问/错误日志（保留天数 0 表示不清理）
static int run_cleanup(void) {
  int access_days = g_env.api_access_log_retention_days;
  int error_days = g_env.api_error_log_retention_days;
  log_info("apilog-cron", "清理开始 accessDays=%d errorDays=%d", access_days, error_days);
  if (access_days > 0) {
    char cutoff[32];
    days_ago_utc(access_days, cutoff, sizeof(cutoff));
    long n = db_apilog_clean_before("api_access_log", cutoff);
    log_info("apilog-cron", "访问日志删除 %ld 条", n);
  }
  if (error_days > 0) {
    char cutoff[32];
    days_ago_utc(error_days, cutoff, sizeof(cutoff));
    long n = db_apilog_clean_before("api_error_log", cutoff);
    log_info("apilog-cron", "错误日志删除 %ld 条", n);
  }
  return 0;
}

#define APILOG_CRON_NAME "infra.apiLogCleanup"
#define APILOG_CRON_EXPR "0 2 * * *"  // 每天 02:00（业务时区，对齐 NestJS）

static void *apilog_cron_loop(void *arg) {
  (void)arg;
  long now = (long)time(NULL);
  int wait = 60 - (int)(now % 60);
  if (wait > 0 && wait < 60) sleep(wait);
  long last_minute = -1;
  for (;;) {
    long current_minute = (long)(time(NULL) / 60);
    char expr5[256];
    cron_normalize(APILOG_CRON_EXPR, expr5, sizeof(expr5));
    if (cron_matches_minute(expr5, (time_t)(current_minute * 60 + 59), g_env.biz_timezone)
        && last_minute != current_minute) {
      last_minute = current_minute;
      // 监控页禁用：fail-closed（命中跳过）
      if (!redis_sismember(RK_CRON_TRACKER_DISABLED, APILOG_CRON_NAME)) {
        char lockbuf[256];
        rk_cron_tracker_lock(lockbuf, sizeof(lockbuf), APILOG_CRON_NAME);
        if (redis_set_px_nx(lockbuf, "1", APILOG_LOCK_TTL_MS)) {  // 抢到锁才执行，跨后端恰好一次
          time_t started = time(NULL);
          int rc = run_cleanup();
          record_run(APILOG_CRON_NAME, started, rc);
          redis_del(lockbuf);
        }
      }
    }
    sleep(60);
  }
  return NULL;
}

void api_log_cron_start(void) {
  pthread_t tid;
  if (pthread_create(&tid, NULL, apilog_cron_loop, NULL) == 0) {
    pthread_detach(tid);
    log_info("apilog-cron", "API 日志清理定时任务已启动（60s tick）");
  } else {
    log_error("apilog-cron", "调度线程创建失败");
  }
}
