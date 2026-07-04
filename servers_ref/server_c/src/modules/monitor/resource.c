// monitor 资源趋势端点（表大小快照 / Redis 内存采样）+ 固定内置 cron 驱动线程
// 逐字对齐 NestJS mon_resource.controller.ts + mon_resource_monitor.service.ts + server_go cron_fixed.go
//
// 端点（内部跑 auth_guard + monitor:resource:list）：
//   GET /monitor/resource/table-sizes              最新一批表大小快照
//   GET /monitor/resource/table-sizes/trend?tableName=&days=  指定表趋势
//   GET /monitor/resource/redis-memory             最新 Redis 内存快照
//   GET /monitor/resource/redis-memory/history?limit=         内存历史（仅汇总，剔 topKeys/prefixStats）
//
// 固定 cron（独立 60s tick 线程，对齐 Go systemCron / NestJS @Cron + trackWithLock）：
//   resource.collectTableSizes  "15 */6 * * *"  抢 tracker 锁 → SHOW TABLE STATUS 落库
//   resource.collectRedisMemory "30 * * * *"    抢 tracker 锁 → SCAN 采样 → LPUSH+LTRIM 快照
//   跨端互斥：tracker 锁 qadmin:lock:cron:tracker:{name}；监控页禁用集 fail-closed 跳过；写 last_runs/failures
#include "handlers.h"
#include "common/authz.h"
#include "common/cron_util.h"
#include "modules/monitor/db_monitor.h"
#include "common/redis.h"
#include "common/redis_keys.h"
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

// tracker 锁 TTL（毫秒，对齐 Go 2 分钟）
#define RESOURCE_LOCK_TTL_MS 120000

// 取查询参数（缺失返回 NULL）
static const char *qp(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// GET /monitor/resource/table-sizes
static enum MHD_Result do_table_sizes(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:resource:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char *data = db_monitor_latest_table_sizes_json();
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /monitor/resource/table-sizes/trend?tableName=&days=
static enum MHD_Result do_table_trend(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:resource:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  const char *table_name = qp(conn, "tableName");
  if (!table_name || !table_name[0]) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  const char *days_s = qp(conn, "days");
  int days = days_s ? atoi(days_s) : 7;
  if (days_s && days < 1) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");
  char *data = db_monitor_table_size_trend_json(table_name, days);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// GET /monitor/resource/redis-memory（最新快照，无则 null）
static enum MHD_Result do_redis_memory(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:resource:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char *raw = redis_lindex(RK_SYS_MEM_SNAPSHOT, 0);
  // raw 本身即 data JSON（对象或 null）。直传，无则 "null"
  if (raw) {
    enum MHD_Result ret = http_send_ok(conn, lang, raw);
    free(raw);
    return ret;
  }
  return http_send_ok(conn, lang, "null");
}

// GET /monitor/resource/redis-memory/history?limit=（仅汇总，剔 topKeys/prefixStats）
static enum MHD_Result do_redis_memory_history(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:resource:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  const char *limit_s = qp(conn, "limit");
  int limit = limit_s ? atoi(limit_s) : 24;
  if (limit_s && limit < 1) return http_send_biz_error(conn, lang, "VALIDATION_FAILED");

  int n = 0;
  char **items = redis_lrange(RK_SYS_MEM_SNAPSHOT, 0, limit - 1, &n);
  cJSON *arr = cJSON_CreateArray();
  for (int i = 0; i < n; i++) {
    cJSON *o = cJSON_Parse(items[i]); // Redis 反序列化边界，防损坏 JSON
    if (!o) continue;
    cJSON *s = cJSON_CreateObject();
    cJSON *v;
    if ((v = cJSON_GetObjectItem(o, "snapshotAt"))) cJSON_AddItemToObject(s, "snapshotAt", cJSON_Duplicate(v, 1));
    if ((v = cJSON_GetObjectItem(o, "totalKeys"))) cJSON_AddItemToObject(s, "totalKeys", cJSON_Duplicate(v, 1));
    if ((v = cJSON_GetObjectItem(o, "usedMemory"))) cJSON_AddItemToObject(s, "usedMemory", cJSON_Duplicate(v, 1));
    if ((v = cJSON_GetObjectItem(o, "usedMemoryHuman"))) cJSON_AddItemToObject(s, "usedMemoryHuman", cJSON_Duplicate(v, 1));
    if ((v = cJSON_GetObjectItem(o, "sampledKeys"))) cJSON_AddItemToObject(s, "sampledKeys", cJSON_Duplicate(v, 1));
    cJSON_AddItemToArray(arr, s);
    cJSON_Delete(o);
  }
  redis_free_array(items, n);

  char *djson = cJSON_PrintUnformatted(arr);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(arr);
  return ret;
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_resource_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/monitor/resource";
  size_t blen = strlen(base);
  int is_resource = strcmp(p, base) == 0 || strncmp(p, "/monitor/resource/", 18) == 0;
  if (!is_resource) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen; // "" | "/table-sizes" | "/table-sizes/trend" | "/redis-memory" | "/redis-memory/history"
  if (strcmp(m, "GET") == 0) {
    if (strcmp(rest, "/table-sizes") == 0) return do_table_sizes(conn, ctx);
    if (strcmp(rest, "/table-sizes/trend") == 0) return do_table_trend(conn, ctx);
    if (strcmp(rest, "/redis-memory") == 0) return do_redis_memory(conn, ctx);
    if (strcmp(rest, "/redis-memory/history") == 0) return do_redis_memory_history(conn, ctx);
  }
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

// ========== Redis 内存采样（cron 用，对齐 NestJS _collectRedisMemory / Go sampleRedisMemorySnapshot）==========

static int collect_redis_memory(void) {
  char *info = redis_info("memory");
  long dbsize = redis_dbsize();
  long used_memory = 0;
  char used_human[64] = "0B";
  if (info) {
    const char *p = strstr(info, "used_memory:");
    if (p) used_memory = atol(p + strlen("used_memory:"));
    const char *h = strstr(info, "used_memory_human:");
    if (h) {
      h += strlen("used_memory_human:");
      int i = 0;
      while (h[i] && h[i] != '\r' && h[i] != '\n' && i < (int)sizeof(used_human) - 1) { used_human[i] = h[i]; i++; }
      used_human[i] = '\0';
    }
    free(info);
  }

  // SCAN 采样最多 2000 个 key，逐个 MEMORY USAGE / TYPE / TTL（对齐 NestJS sampleSize=2000 topN=50 prefix=30）
  const int sample_size = 2000, top_n = 50, prefix_top = 30;
  int n = 0;
  redis_key_mem_t *samples = redis_scan_mem_sample(sample_size, &n);

  // topKeys：按 bytes 降序（简单选择排序索引，n<=2000 可接受）
  int *idx = malloc(sizeof(int) * (n > 0 ? n : 1));
  for (int i = 0; i < n; i++) idx[i] = i;
  for (int i = 0; i < n && i < top_n; i++) {
    int max_j = i;
    for (int j = i + 1; j < n; j++) if (samples[idx[j]].bytes > samples[idx[max_j]].bytes) max_j = j;
    int t = idx[i]; idx[i] = idx[max_j]; idx[max_j] = t;
  }
  cJSON *top_keys = cJSON_CreateArray();
  for (int i = 0; i < n && i < top_n; i++) {
    redis_key_mem_t *k = &samples[idx[i]];
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "key", k->key);
    cJSON_AddNumberToObject(o, "bytes", (double)k->bytes);
    cJSON_AddStringToObject(o, "type", k->type);
    cJSON_AddNumberToObject(o, "ttl", (double)k->ttl);
    cJSON_AddItemToArray(top_keys, o);
  }
  free(idx);

  // 按前缀（前两段）聚合 {count,totalBytes}
  cJSON *prefix_map = cJSON_CreateObject();
  for (int i = 0; i < n; i++) {
    const char *key = samples[i].key;
    char prefix[256];
    // 取前两个冒号段
    const char *c1 = strchr(key, ':');
    if (c1) {
      const char *c2 = strchr(c1 + 1, ':');
      int len = c2 ? (int)(c2 - key) : (int)strlen(key);
      if (len >= (int)sizeof(prefix)) len = sizeof(prefix) - 1;
      memcpy(prefix, key, len);
      prefix[len] = '\0';
    } else {
      snprintf(prefix, sizeof(prefix), "%s", key);
    }
    cJSON *e = cJSON_GetObjectItem(prefix_map, prefix);
    if (e) {
      cJSON *cnt = cJSON_GetObjectItem(e, "count");
      cJSON *tb = cJSON_GetObjectItem(e, "totalBytes");
      cJSON_SetNumberValue(cnt, cnt->valuedouble + 1);
      cJSON_SetNumberValue(tb, tb->valuedouble + samples[i].bytes);
    } else {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "count", 1);
      cJSON_AddNumberToObject(o, "totalBytes", (double)samples[i].bytes);
      cJSON_AddItemToObject(prefix_map, prefix, o);
    }
  }
  // prefix_map → 按 totalBytes 降序取前 30
  // 先收集到指针数组排序，再重建 cJSON 数组（cJSON 无原地 swap）
  int pn = 0;
  cJSON *pit = NULL;
  cJSON_ArrayForEach(pit, prefix_map) pn++;
  cJSON **parr = malloc(sizeof(cJSON *) * (pn > 0 ? pn : 1));
  int pi = 0;
  cJSON_ArrayForEach(pit, prefix_map) parr[pi++] = pit;
  // 选择排序前 prefix_top 个（pn 通常很小）
  for (int i = 0; i < pn && i < prefix_top; i++) {
    int max_j = i;
    for (int j = i + 1; j < pn; j++) {
      double bj = cJSON_GetObjectItem(parr[j], "totalBytes")->valuedouble;
      double bm = cJSON_GetObjectItem(parr[max_j], "totalBytes")->valuedouble;
      if (bj > bm) max_j = j;
    }
    cJSON *t = parr[i]; parr[i] = parr[max_j]; parr[max_j] = t;
  }
  cJSON *prefix_stats = cJSON_CreateArray();
  for (int i = 0; i < pn && i < prefix_top; i++) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "prefix", parr[i]->string);
    cJSON_AddItemToObject(o, "count", cJSON_Duplicate(cJSON_GetObjectItem(parr[i], "count"), 1));
    cJSON_AddItemToObject(o, "totalBytes", cJSON_Duplicate(cJSON_GetObjectItem(parr[i], "totalBytes"), 1));
    cJSON_AddItemToArray(prefix_stats, o);
  }
  free(parr);
  cJSON_Delete(prefix_map);

  redis_free_mem_sample(samples, n);

  // 快照 snapshotAt UTC ISO
  time_t now = time(NULL);
  struct tm tmv;
  gmtime_r(&now, &tmv);
  char ts[32];
  strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", &tmv);

  cJSON *snap = cJSON_CreateObject();
  cJSON_AddStringToObject(snap, "snapshotAt", ts);
  cJSON_AddNumberToObject(snap, "totalKeys", (double)dbsize);
  cJSON_AddNumberToObject(snap, "usedMemory", (double)used_memory);
  cJSON_AddStringToObject(snap, "usedMemoryHuman", used_human);
  cJSON_AddNumberToObject(snap, "sampledKeys", (double)n);
  cJSON_AddItemToObject(snap, "topKeys", top_keys);
  cJSON_AddItemToObject(snap, "prefixStats", prefix_stats);

  char *json = cJSON_PrintUnformatted(snap);
  redis_lpush_trim(RK_SYS_MEM_SNAPSHOT, json, RK_MEM_SNAPSHOT_MAX);
  free(json);
  cJSON_Delete(snap);
  return 0;
}

// ========== 固定 cron 驱动线程 ==========

typedef struct {
  const char *name;
  const char *cron;        // 标准 5 段
  int (*fn)(void);
} fixed_job_t;

static int run_collect_table_sizes(void) {
  db_result_t r = db_monitor_collect_table_sizes();
  if (!r.ok) { log_error("resource-cron", "表大小采集失败: %s", r.err); return -1; }
  return 0;
}

static const fixed_job_t FIXED_JOBS[] = {
  { "resource.collectTableSizes", "15 */6 * * *", run_collect_table_sizes },
  { "resource.collectRedisMemory", "30 * * * *", collect_redis_memory },
};
#define FIXED_JOB_COUNT ((int)(sizeof(FIXED_JOBS) / sizeof(FIXED_JOBS[0])))

// 写 tracker last_runs / failures（对齐 Go recordCronRun）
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
  if (run_err != 0) cJSON_AddStringToObject(lr, "error", "采集失败");
  char *json = cJSON_PrintUnformatted(lr);
  redis_hset(RK_CRON_TRACKER_LAST_RUNS, name, json);
  free(json);
  cJSON_Delete(lr);

  if (run_err == 0) redis_hset(RK_CRON_TRACKER_FAILURES, name, "0");
  else redis_hincrby(RK_CRON_TRACKER_FAILURES, name, 1);
}

// 跑一个固定任务：禁用检查(fail-closed) → 抢 tracker 锁 → 执行 → 记 tracker 状态
static void run_fixed_job(const fixed_job_t *job) {
  // 监控页禁用：fail-closed —— SISMEMBER 命中则跳过（读失败 redis_sismember 返回 false，按未禁用处理）
  if (redis_sismember(RK_CRON_TRACKER_DISABLED, job->name)) return;

  char lockbuf[256];
  rk_cron_tracker_lock(lockbuf, sizeof(lockbuf), job->name);
  if (!redis_set_px_nx(lockbuf, "1", RESOURCE_LOCK_TTL_MS)) return; // 他端已执行

  time_t started = time(NULL);
  int rc = job->fn();
  record_run(job->name, started, rc);
  redis_del(lockbuf); // 持锁者执行完释放
}

static void *resource_cron_loop(void *arg) {
  (void)arg;
  // 对齐分钟边界
  long now = (long)time(NULL);
  int wait = 60 - (int)(now % 60);
  if (wait > 0 && wait < 60) sleep(wait);
  long last_minute[FIXED_JOB_COUNT];
  for (int i = 0; i < FIXED_JOB_COUNT; i++) last_minute[i] = -1;

  for (;;) {
    long current_minute = (long)(time(NULL) / 60);
    char expr5[256];
    for (int i = 0; i < FIXED_JOB_COUNT; i++) {
      cron_normalize(FIXED_JOBS[i].cron, expr5, sizeof(expr5));
      if (!cron_matches_minute(expr5, (time_t)(current_minute * 60 + 59), g_env.biz_timezone)) continue;
      if (last_minute[i] == current_minute) continue; // 本端本分钟已触发，防抖
      last_minute[i] = current_minute;
      run_fixed_job(&FIXED_JOBS[i]);
    }
    sleep(60);
  }
  return NULL;
}

void resource_cron_start(void) {
  pthread_t tid;
  if (pthread_create(&tid, NULL, resource_cron_loop, NULL) == 0) {
    pthread_detach(tid);
    log_info("resource-cron", "资源采集定时任务已启动（60s tick）");
  } else {
    log_error("resource-cron", "调度线程创建失败");
  }
}
