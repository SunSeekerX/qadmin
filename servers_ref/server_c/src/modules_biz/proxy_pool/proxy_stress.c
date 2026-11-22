// 代理池压测端点 + SSE 流式进度 + 跨 worker 停止订阅线程
// 逐字对齐 NestJS proxy_stress.service.ts/proxy_pool.controller.ts（stress 段）+ proxy_redis_keys.ts
//
// 端点（base=/proxy，与 proxy CRUD 共用前缀；仅认领 /proxy/stress-test*）：
//   POST /proxy/stress-test                启动压测任务（返回 {taskId,ticket}）       biz:proxy:edit
//   GET  /proxy/stress-test/stream/:taskId 压测 SSE 实时进度（ticket 认证，公开无 JWT）
//   POST /proxy/stress-test/stop/:taskId   停止压测任务（PUBLISH stop 信号）           biz:proxy:edit
//   GET  /proxy/stress-test/tasks          运行中任务列表（租户索引过滤 running）  仅登录
//   GET  /proxy/stress-test/targets        预设压测目标（静态数组）                    仅登录
//
// 任务编排（全局状态在 Redis，跨 worker 一致）：
//   - active_count INCR/DECR 限并发（> MAX_CONCURRENT=2 拒绝），incr 后设兜底 TTL
//   - task Hash{status,ticket,createdAt,proxyId,mode,result?,error?} TTL 10min
//   - progress:{taskId} Pub/Sub 推送进度快照（SSE 订阅）
//   - stop:{taskId} Pub/Sub 跨 worker 停止信号（全局订阅线程 psubscribe stop:* → abort 本地任务）
//
// 实际打流量：server_c 无对外 HTTP 客户端（无 libcurl/裸 socket 出站封装），无法真正发起压测请求。
//   任务/SSE/Pub-Sub 全链路骨架完整，但「实际流量」未实现：worker 线程校验代理存在后，
//   以占位错误（STRESS_PLACEHOLDER_ERR）作为终态发布 + 落 Hash（见 knownGaps）。
#include "handlers.h"
#include "common/authz.h"
#include "modules_biz/proxy_pool/proxy_scope.h"
#include "modules_biz/proxy_pool/db_proxy_health.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/env.h"
#include "common/http.h"
#include "common/log.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <hiredis/hiredis.h>
#include <openssl/rand.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

// 占位错误：无对外 HTTP 客户端，无法真正打流量
#define STRESS_PLACEHOLDER_ERR "server_c 无对外 HTTP 客户端，压测未实现"

// ========== 本地运行中任务表（跨 worker stop 订阅 → 置 abort 标志）==========
// 容量略大于 MAX_CONCURRENT，给惰性回收留余量
#define LOCAL_TASKS_CAP 8
typedef struct {
  char task_id[64];
  volatile int aborted;
  int used;
} stress_local_t;

static stress_local_t g_local[LOCAL_TASKS_CAP];
static pthread_mutex_t g_local_mu = PTHREAD_MUTEX_INITIALIZER;

// 注册本地任务，返回是否成功（表满则失败，但不阻塞任务运行）
static void local_register(const char *task_id) {
  pthread_mutex_lock(&g_local_mu);
  for (int i = 0; i < LOCAL_TASKS_CAP; i++) {
    if (!g_local[i].used) {
      snprintf(g_local[i].task_id, sizeof(g_local[i].task_id), "%s", task_id);
      g_local[i].aborted = 0;
      g_local[i].used = 1;
      break;
    }
  }
  pthread_mutex_unlock(&g_local_mu);
}

static void local_unregister(const char *task_id) {
  pthread_mutex_lock(&g_local_mu);
  for (int i = 0; i < LOCAL_TASKS_CAP; i++) {
    if (g_local[i].used && strcmp(g_local[i].task_id, task_id) == 0) { g_local[i].used = 0; break; }
  }
  pthread_mutex_unlock(&g_local_mu);
}

// 置 abort 标志（stop 订阅线程调用）。本地不存在该任务返回 false
static bool local_abort(const char *task_id) {
  bool hit = false;
  pthread_mutex_lock(&g_local_mu);
  for (int i = 0; i < LOCAL_TASKS_CAP; i++) {
    if (g_local[i].used && strcmp(g_local[i].task_id, task_id) == 0) { g_local[i].aborted = 1; hit = true; break; }
  }
  pthread_mutex_unlock(&g_local_mu);
  return hit;
}

static int local_is_aborted(const char *task_id) {
  int v = 0;
  pthread_mutex_lock(&g_local_mu);
  for (int i = 0; i < LOCAL_TASKS_CAP; i++) {
    if (g_local[i].used && strcmp(g_local[i].task_id, task_id) == 0) { v = g_local[i].aborted; break; }
  }
  pthread_mutex_unlock(&g_local_mu);
  return v;
}

// ========== 工具 ==========

// 16 字节随机 → 32 位十六进制串（对齐 NestJS crypto.randomBytes(16).toString('hex')）
static void rand_hex32(char *out, int size) {
  unsigned char b[16];
  if (RAND_bytes(b, sizeof(b)) != 1) {
    // 极少失败：退化用时间+pid 兜底（仅本地标识，不做密钥用途）
    long seed = (long)time(NULL) ^ ((long)getpid() << 16);
    for (int i = 0; i < 16; i++) b[i] = (unsigned char)((seed >> ((i % 8) * 8)) ^ (i * 31));
  }
  static const char hx[] = "0123456789abcdef";
  int j = 0;
  for (int i = 0; i < 16 && j + 2 < size; i++) { out[j++] = hx[b[i] >> 4]; out[j++] = hx[b[i] & 0xf]; }
  out[j] = '\0';
}

// 当前毫秒时间戳
static long now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  return (long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// 有效压测模式（对齐 NestJS VALID_MODES）
static bool valid_mode(const char *m) {
  if (!m) return false;
  return strcmp(m, "count") == 0 || strcmp(m, "duration") == 0 || strcmp(m, "step") == 0 ||
         strcmp(m, "bandwidth") == 0 || strcmp(m, "explore") == 0 || strcmp(m, "socks_diag") == 0;
}

// 取查询参数
static const char *qp(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 独立订阅连接（hiredis 同步），与全局命令连接分离。失败返回 NULL
static redisContext *stress_sub_connect(void) {
  struct timeval tv = { 2, 0 };
  redisContext *c = redisConnectWithTimeout(g_env.redis_host, g_env.redis_port, tv);
  if (c == NULL || c->err) { if (c) redisFree(c); return NULL; }
  if (g_env.redis_password && g_env.redis_password[0]) {
    redisReply *r = redisCommand(c, "AUTH %s", g_env.redis_password);
    if (r) freeReplyObject(r);
  }
  redisReply *sel = redisCommand(c, "SELECT %d", g_env.redis_db);
  if (sel) freeReplyObject(sel);
  return c;
}

// 直发原始 JSON（非信封），用于 SSE 端点的 404/403 错误（对齐 NestJS res.status().json()）
static enum MHD_Result send_raw_error(struct MHD_Connection *conn, int http_status, const char *err_msg) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", err_msg);
  char *s = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  struct MHD_Response *resp = MHD_create_response_from_buffer(strlen(s), s, MHD_RESPMEM_MUST_COPY);
  MHD_add_response_header(resp, "Content-Type", "application/json; charset=utf-8");
  MHD_add_response_header(resp, "Access-Control-Allow-Origin", "*");
  enum MHD_Result ret = MHD_queue_response(conn, http_status, resp);
  MHD_destroy_response(resp);
  free(s);
  return ret;
}

// ========== 占位压测 worker 线程 ==========
// 真实流量未实现：校验代理存在后以占位错误终结。全链路（active_count/Hash/progress Pub/Sub）走通

typedef struct {
  char task_id[64];
  long proxy_id;
  long tenant_id;
} stress_job_t;

// 终态落库 + 广播 + DECR active_count（status ∈ done/stopped/error）
static void finish_task(const char *task_id, const char *status, const char *error_msg) {
  char task_key[128];
  rk_proxy_stress_task(task_key, sizeof(task_key), task_id);
  redis_hset(task_key, "status", status);
  if (error_msg) redis_hset(task_key, "error", error_msg);
  redis_expire(task_key, RK_TTL_PROXY_STRESS_TASK);
  char *owner = redis_hget(task_key, "tenantId");
  if (owner) {
    char tenant_tasks[128];
    snprintf(tenant_tasks, sizeof(tenant_tasks), "qadmin:proxy:stress:tenant:%ld:tasks", atol(owner));
    redis_srem(tenant_tasks, task_id);
    free(owner);
  }

  // 广播终态快照 {type:status, data:{error?}}
  char prog_ch[128];
  rk_proxy_stress_progress(prog_ch, sizeof(prog_ch), task_id);
  cJSON *snap = cJSON_CreateObject();
  cJSON_AddStringToObject(snap, "type", status);
  cJSON *data = cJSON_CreateObject();
  if (error_msg) cJSON_AddStringToObject(data, "error", error_msg);
  cJSON_AddItemToObject(snap, "data", data);
  char *sj = cJSON_PrintUnformatted(snap);
  redis_publish(prog_ch, sj);
  free(sj);
  cJSON_Delete(snap);

  redis_decr(RK_PROXY_STRESS_ACTIVE_COUNT);
}

// 发一条 progress 快照（给 SSE 流式路径喂数据，验证 Pub/Sub 全链路）
static void publish_progress(const char *task_id) {
  char prog_ch[128];
  rk_proxy_stress_progress(prog_ch, sizeof(prog_ch), task_id);
  cJSON *snap = cJSON_CreateObject();
  cJSON_AddStringToObject(snap, "type", "progress");
  cJSON_AddNumberToObject(snap, "completed", 0);
  cJSON_AddNumberToObject(snap, "total", 0);
  cJSON_AddNumberToObject(snap, "rps", 0);
  cJSON_AddNumberToObject(snap, "errorRate", 0);
  char *sj = cJSON_PrintUnformatted(snap);
  redis_publish(prog_ch, sj);
  free(sj);
  cJSON_Delete(snap);
}

static void *stress_worker(void *arg) {
  stress_job_t *job = (stress_job_t *)arg;
  local_register(job->task_id);

  // 校验代理存在（对齐 NestJS runStressTest：代理不存在 → error "代理 N 不存在"）
  bool found = false;
  proxy_health_row_t p = db_proxy_health_get(job->tenant_id, job->proxy_id, &found);
  (void)p;

  // 先发一条 progress（让已连接的 SSE 收到 Pub/Sub 消息，验证全链路）
  publish_progress(job->task_id);

  // 短暂运行窗口（分片检查 abort），给 SSE 连接 + stop 信号留时间
  for (int i = 0; i < 8; i++) {
    if (local_is_aborted(job->task_id)) break;
    usleep(50 * 1000);  // 50ms * 8 = 400ms
  }

  if (local_is_aborted(job->task_id)) {
    finish_task(job->task_id, "stopped", "任务已停止");
  } else if (!found) {
    char err[64];
    snprintf(err, sizeof(err), "代理 %ld 不存在", job->proxy_id);
    finish_task(job->task_id, "error", err);
  } else {
    // 代理存在但无对外 HTTP 客户端，无法真正打流量 → 占位错误终态（见 knownGaps）
    finish_task(job->task_id, "error", STRESS_PLACEHOLDER_ERR);
  }

  local_unregister(job->task_id);
  free(job);
  return NULL;
}

// ========== 端点：启动 ==========

static enum MHD_Result do_start(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *body = (ctx->body && ctx->body_len) ? cJSON_Parse(ctx->body) : NULL;
  if (!body) return http_send_error(conn, lang, 400, "请求体无效");

  cJSON *pid = cJSON_GetObjectItem(body, "proxyId");
  long proxy_id = cJSON_IsNumber(pid) ? (long)pid->valuedouble : 0;
  if (proxy_id <= 0) { cJSON_Delete(body); return http_send_error(conn, lang, 400, "proxyId 必填"); }

  cJSON *md = cJSON_GetObjectItem(body, "mode");
  const char *mode = (cJSON_IsString(md) && md->valuestring) ? md->valuestring : "";
  if (!valid_mode(mode)) { cJSON_Delete(body); return http_send_error(conn, lang, 400, "无效的压测模式"); }

  bool found = false;
  db_proxy_health_get(proxy_tenant(ctx), proxy_id, &found);
  if (!found) { cJSON_Delete(body); return http_send_biz_error(conn, lang, "NOT_FOUND"); }

  // Redis 原子检查并发限制（INCR 后超限则回退 DECR），对齐 NestJS startTask
  long active = redis_incr(RK_PROXY_STRESS_ACTIVE_COUNT);
  if (active > RK_PROXY_STRESS_MAX_CONCURRENT) {
    redis_decr(RK_PROXY_STRESS_ACTIVE_COUNT);
    cJSON_Delete(body);
    char msg[64];
    snprintf(msg, sizeof(msg), "最多同时运行 %d 个压测任务", RK_PROXY_STRESS_MAX_CONCURRENT);
    return http_send_error(conn, lang, 409, msg);
  }
  redis_expire(RK_PROXY_STRESS_ACTIVE_COUNT, RK_TTL_PROXY_STRESS_ACTIVE_COUNT);

  char task_id[64], ticket[64];
  rand_hex32(task_id, sizeof(task_id));
  rand_hex32(ticket, sizeof(ticket));

  // 落任务 Hash（status=running, ticket, createdAt, proxyId, mode）+ TTL
  char task_key[128];
  rk_proxy_stress_task(task_key, sizeof(task_key), task_id);
  char buf[32];
  redis_hset(task_key, "status", "running");
  redis_hset(task_key, "ticket", ticket);
  snprintf(buf, sizeof(buf), "%ld", now_ms());
  redis_hset(task_key, "createdAt", buf);
  snprintf(buf, sizeof(buf), "%ld", proxy_id);
  redis_hset(task_key, "proxyId", buf);
  redis_hset(task_key, "mode", mode);
  snprintf(buf, sizeof(buf), "%ld", proxy_owner(ctx));
  redis_hset(task_key, "tenantId", buf);
  char tenant_tasks[128];
  snprintf(tenant_tasks, sizeof(tenant_tasks), "qadmin:proxy:stress:tenant:%ld:tasks", proxy_owner(ctx));
  redis_sadd(tenant_tasks, task_id);
  redis_expire(tenant_tasks, RK_TTL_PROXY_STRESS_TASK);
  redis_expire(task_key, RK_TTL_PROXY_STRESS_TASK);
  cJSON_Delete(body);

  // 异步运行 worker（detached）。失败则回滚 active_count + 任务状态
  stress_job_t *job = calloc(1, sizeof(stress_job_t));
  if (!job) {
    finish_task(task_id, "error", "内存不足");
    return http_send_error(conn, lang, 500, "内存不足");
  }
  snprintf(job->task_id, sizeof(job->task_id), "%s", task_id);
  job->proxy_id = proxy_id;
  job->tenant_id = proxy_tenant(ctx);
  pthread_t tid;
  if (pthread_create(&tid, NULL, stress_worker, job) != 0) {
    free(job);
    finish_task(task_id, "error", "压测线程创建失败");
    return http_send_error(conn, lang, 500, "压测线程创建失败");
  }
  pthread_detach(tid);

  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "taskId", task_id);
  cJSON_AddStringToObject(o, "ticket", ticket);
  char *data = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== 端点：停止 ==========

static enum MHD_Result do_stop(struct MHD_Connection *conn, http_ctx_t *ctx, const char *task_id) {
  const char *lang = ctx->accept_language;
  const char *perm = "biz:proxy:edit";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  char owner_key[128];
  rk_proxy_stress_task(owner_key, sizeof(owner_key), task_id);
  char *owner = redis_hget(owner_key, "tenantId");
  bool owned = owner && atol(owner) == proxy_owner(ctx);
  free(owner);
  if (!owned) return http_send_biz_error(conn, lang, "NOT_FOUND");

  // 本地直接 abort；否则 PUBLISH stop 信号让运行该任务的 worker 停止（幂等：已不在跑视为成功）
  if (!local_abort(task_id)) {
    char task_key[128];
    rk_proxy_stress_task(task_key, sizeof(task_key), task_id);
    char *status = redis_hget(task_key, "status");
    if (status && strcmp(status, "running") == 0) {
      char stop_ch[128];
      rk_proxy_stress_stop(stop_ch, sizeof(stop_ch), task_id);
      redis_publish(stop_ch, "stop");
    }
    if (status) free(status);
  }

  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "message", "已停止");
  char *data = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== 端点：任务列表 ==========

static enum MHD_Result do_tasks(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  char tenant_tasks[128];
  snprintf(tenant_tasks, sizeof(tenant_tasks), "qadmin:proxy:stress:tenant:%ld:tasks", proxy_owner(ctx));
  int n = 0;
  char **keys = redis_smembers(tenant_tasks, &n);
  cJSON *arr = cJSON_CreateArray();
  char **task_keys = calloc(n ? n : 1, sizeof(*task_keys));
  int *field_counts = calloc(n ? n : 1, sizeof(*field_counts));
  if (!task_keys || !field_counts) {
    free(task_keys); free(field_counts); redis_free_array(keys, n); cJSON_Delete(arr);
    return http_send_error(conn, lang, 500, "内存不足");
  }
  for (int i = 0; i < n; i++) {
    char key[128];
    rk_proxy_stress_task(key, sizeof(key), keys[i]);
    task_keys[i] = strdup(key);
  }
  char ***tasks = redis_hgetall_batch((const char *const *)task_keys, n, field_counts);
  for (int i = 0; i < n; i++) {
    int fc = field_counts[i];
    char **kv = tasks ? tasks[i] : NULL;
    const char *status = NULL, *created = NULL, *proxyid = NULL, *mode = NULL, *owner = NULL;
    for (int j = 0; j + 1 < fc; j += 2) {
      if (strcmp(kv[j], "tenantId") == 0) owner = kv[j + 1];
      else if (strcmp(kv[j], "status") == 0) status = kv[j + 1];
      else if (strcmp(kv[j], "createdAt") == 0) created = kv[j + 1];
      else if (strcmp(kv[j], "proxyId") == 0) proxyid = kv[j + 1];
      else if (strcmp(kv[j], "mode") == 0) mode = kv[j + 1];
    }
    if (owner && atol(owner) == proxy_owner(ctx) && status && strcmp(status, "running") == 0) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "taskId", keys[i]);
      cJSON_AddStringToObject(o, "status", status);
      cJSON_AddNumberToObject(o, "createdAt", created ? (double)atol(created) : 0);
      cJSON_AddNumberToObject(o, "proxyId", proxyid ? (double)atol(proxyid) : 0);
      cJSON_AddStringToObject(o, "mode", mode ? mode : "");
      cJSON_AddItemToArray(arr, o);
    }
    if (kv) redis_free_array(kv, fc);
  }
  free(tasks); free(field_counts);
  redis_free_array(task_keys, n);
  if (keys) redis_free_array(keys, n);

  // createdAt 降序排序（小数组冒泡即可）
  int cnt = cJSON_GetArraySize(arr);
  for (int i = 0; i < cnt - 1; i++) {
    for (int k = 0; k < cnt - 1 - i; k++) {
      cJSON *a = cJSON_GetArrayItem(arr, k);
      cJSON *b = cJSON_GetArrayItem(arr, k + 1);
      double ca = cJSON_GetObjectItem(a, "createdAt")->valuedouble;
      double cb = cJSON_GetObjectItem(b, "createdAt")->valuedouble;
      if (ca < cb) {
        cJSON *da = cJSON_Duplicate(a, 1);
        cJSON_DeleteItemFromArray(arr, k);
        cJSON_InsertItemInArray(arr, k + 1, da);
      }
    }
  }

  char *data = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== 端点：预设目标 ==========

static enum MHD_Result do_targets(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  // 逐字对齐 NestJS PRESET_TARGETS
  struct { const char *id; const char *label; const char *url; const char *method; } targets[] = {
    { "google", "Google", "https://www.google.com", "HEAD" },
    { "cloudflare", "Cloudflare", "https://1.1.1.1/cdn-cgi/trace", "GET" },
    { "openai", "OpenAI API", "https://api.openai.com/v1/models", "GET" },
    { "anthropic", "Anthropic API", "https://api.anthropic.com/v1/messages", "GET" },
    { "gemini", "Gemini API", "https://generativelanguage.googleapis.com/$discovery/rest", "GET" },
    { "httpbin", "HTTPBin", "https://httpbin.org/get", "GET" },
  };
  cJSON *arr = cJSON_CreateArray();
  for (size_t i = 0; i < sizeof(targets) / sizeof(targets[0]); i++) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", targets[i].id);
    cJSON_AddStringToObject(o, "label", targets[i].label);
    cJSON_AddStringToObject(o, "url", targets[i].url);
    cJSON_AddStringToObject(o, "method", targets[i].method);
    cJSON_AddItemToArray(arr, o);
  }
  char *data = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  enum MHD_Result ret = http_send_ok(conn, lang, data);
  free(data);
  return ret;
}

// ========== 端点：SSE 流式进度 ==========
// 公开（无 JWT），ticket 认证。MHD content-reader 回调流式输出 `data: <json>\n\n`

typedef struct {
  redisContext *sub;       // 订阅连接（NULL=终态即时模式，无需订阅）
  char *pending[2];        // 预置事件队列（connected / 即时终态）
  int pend_count;
  int pend_idx;
  char *outbuf;            // 当前待发送块（malloc）
  size_t out_len, out_off;
  bool finish_after_flush; // 流式模式：收到终态消息后，本块发完即结束
  bool finished;
} sse_stream_t;

// 构造 `data: <json>\n\n`（malloc，调用方 free）
static char *sse_format(const char *json) {
  size_t need = strlen(json) + 16;
  char *s = malloc(need);
  snprintf(s, need, "data: %s\n\n", json);
  return s;
}

// 把 json 包成 SSE 事件入 outbuf
static void sse_queue(sse_stream_t *s, const char *json) {
  if (s->outbuf) free(s->outbuf);
  s->outbuf = sse_format(json);
  s->out_len = strlen(s->outbuf);
  s->out_off = 0;
}

// 判断快照 type 是否终态
static bool sse_type_terminal(const char *json) {
  cJSON *o = cJSON_Parse(json);
  bool term = false;
  if (o) {
    cJSON *t = cJSON_GetObjectItem(o, "type");
    if (cJSON_IsString(t) && t->valuestring)
      term = strcmp(t->valuestring, "done") == 0 || strcmp(t->valuestring, "error") == 0 ||
             strcmp(t->valuestring, "stopped") == 0;
    cJSON_Delete(o);
  }
  return term;
}

static ssize_t sse_reader(void *cls, uint64_t pos, char *buf, size_t max) {
  (void)pos;
  sse_stream_t *s = (sse_stream_t *)cls;

  // 1) 先把当前块剩余字节写出
  if (s->outbuf && s->out_off < s->out_len) {
    size_t n = s->out_len - s->out_off;
    if (n > max) n = max;
    memcpy(buf, s->outbuf + s->out_off, n);
    s->out_off += n;
    if (s->out_off >= s->out_len) {
      free(s->outbuf);
      s->outbuf = NULL;
      s->out_len = s->out_off = 0;
      if (s->finish_after_flush) s->finished = true;
    }
    return (ssize_t)n;
  }

  // 2) 全部刷完且已结束
  if (s->finished) return MHD_CONTENT_READER_END_OF_STREAM;

  // 3) 预置事件队列（connected + 即时终态）
  if (s->pend_idx < s->pend_count) {
    sse_queue(s, s->pending[s->pend_idx]);
    free(s->pending[s->pend_idx]);
    s->pending[s->pend_idx] = NULL;
    s->pend_idx++;
    // 终态即时模式：队列发完即结束
    if (s->sub == NULL && s->pend_idx >= s->pend_count) s->finish_after_flush = true;
    return sse_reader(cls, pos, buf, max);  // 立即开始刷该块
  }

  // 4) 流式模式：阻塞读 Pub/Sub 消息
  if (s->sub == NULL) { s->finished = true; return MHD_CONTENT_READER_END_OF_STREAM; }
  redisReply *reply = NULL;
  if (redisGetReply(s->sub, (void **)&reply) != REDIS_OK) {
    if (reply) freeReplyObject(reply);
    s->finished = true;
    return MHD_CONTENT_READER_END_OF_STREAM;
  }
  // ["message", channel, payload]
  if (reply && reply->type == REDIS_REPLY_ARRAY && reply->elements == 3 &&
      reply->element[0]->str && strcmp(reply->element[0]->str, "message") == 0 &&
      reply->element[2]->str) {
    const char *payload = reply->element[2]->str;
    sse_queue(s, payload);
    if (sse_type_terminal(payload)) s->finish_after_flush = true;
    freeReplyObject(reply);
    return sse_reader(cls, pos, buf, max);
  }
  // 非 message（订阅确认等）：递归取下一条
  if (reply) freeReplyObject(reply);
  return sse_reader(cls, pos, buf, max);
}

static void sse_free(void *cls) {
  sse_stream_t *s = (sse_stream_t *)cls;
  if (!s) return;
  if (s->sub) redisFree(s->sub);
  if (s->outbuf) free(s->outbuf);
  for (int i = 0; i < s->pend_count; i++) if (s->pending[i]) free(s->pending[i]);
  free(s);
}

static enum MHD_Result do_stream(struct MHD_Connection *conn, const char *task_id, const char *ticket) {
  char task_key[128];
  rk_proxy_stress_task(task_key, sizeof(task_key), task_id);
  int fc = 0;
  char **kv = redis_hgetall(task_key, &fc);
  if (fc == 0) { if (kv) redis_free_array(kv, fc); return send_raw_error(conn, 404, "任务不存在"); }

  const char *status = NULL, *t_ticket = NULL, *result = NULL, *error = NULL;
  for (int j = 0; j + 1 < fc; j += 2) {
    if (strcmp(kv[j], "status") == 0) status = kv[j + 1];
    else if (strcmp(kv[j], "ticket") == 0) t_ticket = kv[j + 1];
    else if (strcmp(kv[j], "result") == 0) result = kv[j + 1];
    else if (strcmp(kv[j], "error") == 0) error = kv[j + 1];
  }
  if (!status) { redis_free_array(kv, fc); return send_raw_error(conn, 404, "任务不存在"); }
  if (!ticket || !t_ticket || strcmp(ticket, t_ticket) != 0) { redis_free_array(kv, fc); return send_raw_error(conn, 403, "ticket 无效"); }

  bool terminal = strcmp(status, "done") == 0 || strcmp(status, "error") == 0 || strcmp(status, "stopped") == 0;

  sse_stream_t *s = calloc(1, sizeof(sse_stream_t));

  // connected 事件
  cJSON *con = cJSON_CreateObject();
  cJSON_AddStringToObject(con, "type", "connected");
  cJSON *cd = cJSON_CreateObject();
  cJSON_AddStringToObject(cd, "taskId", task_id);
  cJSON_AddStringToObject(cd, "status", status);
  cJSON_AddItemToObject(con, "data", cd);
  char *con_json = cJSON_PrintUnformatted(con);
  cJSON_Delete(con);
  s->pending[s->pend_count++] = con_json;

  if (terminal) {
    // 终态即时模式：connected + 终态事件，无需订阅
    cJSON *term = cJSON_CreateObject();
    cJSON_AddStringToObject(term, "type", status);
    if (result) {
      cJSON *rd = cJSON_Parse(result);
      cJSON_AddItemToObject(term, "data", rd ? rd : cJSON_CreateObject());
    } else {
      cJSON *ed = cJSON_CreateObject();
      if (error) cJSON_AddStringToObject(ed, "error", error);
      cJSON_AddItemToObject(term, "data", ed);
    }
    char *tj = cJSON_PrintUnformatted(term);
    cJSON_Delete(term);
    s->pending[s->pend_count++] = tj;
    s->sub = NULL;
  } else {
    // 流式模式：先订阅 progress channel，再回读终态消除竞态（对齐 NestJS 先 subscribe 再 recheck）
    s->sub = stress_sub_connect();
    if (s->sub) {
      char prog_ch[128];
      rk_proxy_stress_progress(prog_ch, sizeof(prog_ch), task_id);
      redisReply *sub = redisCommand(s->sub, "SUBSCRIBE %s", prog_ch);
      if (sub) freeReplyObject(sub);
      // 订阅后回读一次终态，补发"初次读取 → subscribe"窗口间完成的任务
      int fc2 = 0;
      char **kv2 = redis_hgetall(task_key, &fc2);
      const char *st2 = NULL, *res2 = NULL, *err2 = NULL;
      for (int j = 0; j + 1 < fc2; j += 2) {
        if (strcmp(kv2[j], "status") == 0) st2 = kv2[j + 1];
        else if (strcmp(kv2[j], "result") == 0) res2 = kv2[j + 1];
        else if (strcmp(kv2[j], "error") == 0) err2 = kv2[j + 1];
      }
      if (st2 && (strcmp(st2, "done") == 0 || strcmp(st2, "error") == 0 || strcmp(st2, "stopped") == 0)) {
        cJSON *term = cJSON_CreateObject();
        cJSON_AddStringToObject(term, "type", st2);
        if (res2) { cJSON *rd = cJSON_Parse(res2); cJSON_AddItemToObject(term, "data", rd ? rd : cJSON_CreateObject()); }
        else { cJSON *ed = cJSON_CreateObject(); if (err2) cJSON_AddStringToObject(ed, "error", err2); cJSON_AddItemToObject(term, "data", ed); }
        char *tj = cJSON_PrintUnformatted(term);
        cJSON_Delete(term);
        s->pending[s->pend_count++] = tj;
        redisFree(s->sub);
        s->sub = NULL;  // 转为终态即时模式
      }
      if (kv2) redis_free_array(kv2, fc2);
    }
    // sub 连接失败时退化为仅发 connected（不致命）
  }
  redis_free_array(kv, fc);

  struct MHD_Response *resp = MHD_create_response_from_callback(MHD_SIZE_UNKNOWN, 4096, &sse_reader, s, &sse_free);
  MHD_add_response_header(resp, "Content-Type", "text/event-stream");
  MHD_add_response_header(resp, "Cache-Control", "no-cache");
  MHD_add_response_header(resp, "Connection", "keep-alive");
  MHD_add_response_header(resp, "X-Accel-Buffering", "no");
  MHD_add_response_header(resp, "Access-Control-Allow-Origin", "*");
  enum MHD_Result ret = MHD_queue_response(conn, 200, resp);
  MHD_destroy_response(resp);
  return ret;
}

// ========== 路由分发 ==========
// base=/proxy，仅认领 /proxy/stress-test 与 /proxy/stress-test/*；其余 *matched=false 交回 router
enum MHD_Result register_proxy_stress_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/proxy/stress-test";
  size_t blen = strlen(base);
  int hit = strcmp(p, base) == 0 || strncmp(p, "/proxy/stress-test/", blen + 1) == 0;
  if (!hit) return MHD_NO;
  *matched = true;
  const char *lang = ctx->accept_language;

  const char *rest = p + blen;  // "" | "/stream/:id" | "/stop/:id" | "/tasks" | "/targets"

  // SSE 流式：公开端点（无 JWT），ticket 认证 —— 必须在 auth_guard 之前
  if (strcmp(m, "GET") == 0 && strncmp(rest, "/stream/", 8) == 0) {
    const char *task_id = rest + 8;
    if (!task_id[0] || strchr(task_id, '/')) return send_raw_error(conn, 404, "任务不存在");
    const char *ticket = qp(conn, "ticket");
    return do_stream(conn, task_id, ticket);
  }

  // 其余端点需登录态
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (strcmp(m, "POST") == 0 && strcmp(rest, "") == 0) return do_start(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/tasks") == 0) return do_tasks(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/targets") == 0) return do_targets(conn, ctx);
  if (strcmp(m, "POST") == 0 && strncmp(rest, "/stop/", 6) == 0) {
    const char *task_id = rest + 6;
    if (!task_id[0] || strchr(task_id, '/')) return http_send_biz_error(conn, lang, "NOT_FOUND");
    return do_stop(conn, ctx, task_id);
  }

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}

// ========== 跨 worker 停止信号订阅线程 ==========
// psubscribe qadmin:proxy:stress:stop:* → 提取 taskId → local_abort（运行该任务的 worker 收到后停止）
// 对齐 NestJS subscribeStopChannel。进程启动时调用一次（main.c）

static void *stress_stop_loop(void *arg) {
  (void)arg;
  char pattern[64];
  rk_proxy_stress_stop(pattern, sizeof(pattern), "*");  // qadmin:proxy:stress:stop:*
  for (;;) {
    redisContext *c = stress_sub_connect();
    if (c == NULL) {
      log_warn("stress-stop", "订阅连接失败，5s 后重试");
      sleep(5);
      continue;
    }
    redisReply *sub = redisCommand(c, "PSUBSCRIBE %s", pattern);
    if (sub == NULL) { redisFree(c); sleep(5); continue; }
    freeReplyObject(sub);
    log_info("stress-stop", "压测停止信号总线已订阅");

    // 阻塞读 ["pmessage", pattern, channel, payload]
    redisReply *reply = NULL;
    while (redisGetReply(c, (void **)&reply) == REDIS_OK) {
      if (reply && reply->type == REDIS_REPLY_ARRAY && reply->elements == 4 &&
          reply->element[0]->str && strcmp(reply->element[0]->str, "pmessage") == 0 &&
          reply->element[2]->str) {
        // channel = qadmin:proxy:stress:stop:{taskId}，取最后一段
        const char *channel = reply->element[2]->str;
        const char *last = strrchr(channel, ':');
        if (last && last[1]) local_abort(last + 1);
      }
      freeReplyObject(reply);
      reply = NULL;
    }
    log_warn("stress-stop", "订阅连接断开，重连");
    redisFree(c);
    sleep(2);
  }
  return NULL;
}

void proxy_stress_start(void) {
  pthread_t tid;
  if (pthread_create(&tid, NULL, stress_stop_loop, NULL) == 0) {
    pthread_detach(tid);
  } else {
    log_error("stress-stop", "订阅线程创建失败");
  }
}
