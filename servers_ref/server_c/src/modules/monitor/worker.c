// Worker 监控端点（在线 worker 列表 + 指标聚合）。逐字对齐 NestJS mon_worker_registry.service.ts + mon_worker.controller.ts
// 复用 login 切片已建的 worker 注册/心跳基础（src/worker.c 写 qadmin:workers + 心跳 key），此处只做只读聚合：
//   getOnlineWorkers: HGETALL qadmin:workers → 逐个 EXISTS 心跳 key → 在留下/不在则 HDEL 惰性清理
//   getWorkerList:    在线 worker 的注册项 JSON 反序列化（系统边界，防损坏）投影 {id,lang,pid,hostname,startedAt}
//   getAllWorkerMetrics: 聚合在线 worker 的 process 快照 → {workers,metrics,slots}
// 路由经 register_worker_routes 统一接入 router.c（签名对齐 register_notice_routes）
#include "handlers.h"
#include "common/authz.h"
#include "modules/monitor/mon_worker.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "worker/worker.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// 查询参数取值
static const char *q(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// 趋势基础形状 { eventLoop:[], memory:[], mysqlPool:[] }（对齐 NestJS TrendsData）
// C 端无事件循环/GC/连接池滑动窗口采样（EL/GC 采样为 knownGap），返回空序列占位
static cJSON *empty_trends(void) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddItemToObject(o, "eventLoop", cJSON_CreateArray());
  cJSON_AddItemToObject(o, "memory", cJSON_CreateArray());
  cJSON_AddItemToObject(o, "mysqlPool", cJSON_CreateArray());
  return o;
}

// 收集在线 worker id（心跳存在判定 + 惰性清理过期注册项）。返回 cJSON 字符串数组（调用方 Delete）
static cJSON *collect_online_workers(void) {
  cJSON *online = cJSON_CreateArray();
  int n = 0;
  char **kv = redis_hgetall(RK_WORKERS, &n); // 扁平 [field0,val0,field1,val1,...]
  char keybuf[300];
  for (int i = 0; i + 1 < n; i += 2) {
    const char *wid = kv[i];
    if (redis_exists(rk_worker_heartbeat(keybuf, sizeof(keybuf), wid))) {
      cJSON_AddItemToArray(online, cJSON_CreateString(wid));
    } else {
      redis_hdel(RK_WORKERS, wid); // 惰性清理：心跳失效的注册项摘除
    }
  }
  redis_free_array(kv, n);
  return online;
}

// 取在线 worker 的注册项投影数组（{id,lang,pid,hostname,startedAt}）。调用方 Delete
static cJSON *build_worker_list(void) {
  int n = 0;
  char **kv = redis_hgetall(RK_WORKERS, &n);
  // 先算在线集合
  cJSON *online = collect_online_workers();

  cJSON *list = cJSON_CreateArray();
  for (int i = 0; i + 1 < n; i += 2) {
    const char *wid = kv[i];
    const char *json = kv[i + 1];
    // 仅保留在线 worker
    bool is_online = false;
    cJSON *o = NULL;
    cJSON_ArrayForEach(o, online) {
      if (cJSON_IsString(o) && strcmp(o->valuestring, wid) == 0) { is_online = true; break; }
    }
    if (!is_online) continue;

    // Redis 反序列化是系统边界，防损坏/跨语言格式不一致的 JSON
    cJSON *info = cJSON_Parse(json);
    if (!info) continue;
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", wid);
    cJSON *lang = cJSON_GetObjectItem(info, "lang");
    cJSON *pid = cJSON_GetObjectItem(info, "pid");
    cJSON *host = cJSON_GetObjectItem(info, "hostname");
    cJSON *started = cJSON_GetObjectItem(info, "startedAt");
    cJSON_AddStringToObject(item, "lang", (cJSON_IsString(lang) && lang->valuestring) ? lang->valuestring : "");
    cJSON_AddNumberToObject(item, "pid", cJSON_IsNumber(pid) ? pid->valuedouble : 0);
    cJSON_AddStringToObject(item, "hostname", (cJSON_IsString(host) && host->valuestring) ? host->valuestring : "");
    cJSON_AddStringToObject(item, "startedAt", (cJSON_IsString(started) && started->valuestring) ? started->valuestring : "");
    cJSON_AddItemToArray(list, item);
    cJSON_Delete(info);
  }
  cJSON_Delete(online);
  redis_free_array(kv, n);
  return list;
}

// GET /monitor/worker/list 在线 worker 列表
static enum MHD_Result do_worker_list(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:resource:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *list = build_worker_list();
  char *djson = cJSON_PrintUnformatted(list);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(list);
  return ret;
}

// GET /monitor/worker/metrics 聚合所有在线 worker 的 process 快照 → {workers,metrics,slots}
static enum MHD_Result do_worker_metrics(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:resource:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *data = mon_worker_build_metrics();
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// 聚合在线 worker 的 process 快照 → {workers,metrics,slots}（供端点与 dashboard 复用）
cJSON *mon_worker_build_metrics(void) {
  cJSON *raw_workers = build_worker_list();
  cJSON *workers = cJSON_CreateArray();
  cJSON *metrics = cJSON_CreateObject();
  cJSON *slots = cJSON_CreateObject();

  cJSON *w = NULL;
  char keybuf[300];
  cJSON_ArrayForEach(w, raw_workers) {
    cJSON *id = cJSON_GetObjectItem(w, "id");
    const char *wid = (cJSON_IsString(id) && id->valuestring) ? id->valuestring : "";
    if (!wid[0]) continue;

    char *snap = redis_get(rk_worker_snapshot(keybuf, sizeof(keybuf), wid, "process"));
    cJSON *parsed = NULL;
    if (snap) {
      parsed = cJSON_Parse(snap); // 反序列化边界，防损坏 JSON 拖垮整个聚合
      free(snap);
    }
    bool has_metrics = parsed != NULL;
    cJSON_AddItemToObject(metrics, wid, parsed ? parsed : cJSON_CreateNull());

    // worker 投影 + hasMetrics/hasSlots 标记（C 端无 slots 概念，恒 false）
    cJSON *wi = cJSON_Duplicate(w, 1);
    cJSON_AddBoolToObject(wi, "hasMetrics", has_metrics);
    cJSON_AddBoolToObject(wi, "hasSlots", false);
    cJSON_AddItemToArray(workers, wi);

    cJSON *slot = cJSON_CreateObject();
    cJSON_AddNumberToObject(slot, "totalConcurrent", 0);
    cJSON_AddNumberToObject(slot, "totalWaiting", 0);
    cJSON_AddItemToObject(slots, wid, slot);
  }
  cJSON_Delete(raw_workers);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "workers", workers);
  cJSON_AddItemToObject(data, "metrics", metrics);
  cJSON_AddItemToObject(data, "slots", slots);
  return data;
}

// 取某 worker 的 trends 快照（Redis），解析失败/缺失返回 NULL。调用方 Delete
static cJSON *read_worker_trends(const char *wid) {
  char keybuf[300];
  char *snap = redis_get(rk_worker_snapshot(keybuf, sizeof(keybuf), wid, "trends"));
  if (!snap) return NULL;
  cJSON *parsed = cJSON_Parse(snap); // 反序列化边界，防损坏 JSON
  free(snap);
  return parsed;
}

// GET /monitor/worker/trends 趋势数据（对齐 NestJS getTrends；C 端本地序列为空占位，EL/GC 采样 knownGap）
// 无 workerId → 本端趋势；workerId=all → {wid:trends} 全量；workerId=本端 → 本端；其它 → 该 worker 快照或 null
static enum MHD_Result do_worker_trends(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:resource:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  const char *wid = q(conn, "workerId");
  const char *self = worker_id();
  cJSON *data;

  if (!wid || !wid[0]) {
    data = empty_trends(); // 本端趋势：C 端无采样序列，空占位
  } else if (strcmp(wid, "all") == 0) {
    // 全量：在线 worker 各自快照，本端用空占位
    data = cJSON_CreateObject();
    cJSON *online = collect_online_workers();
    cJSON *o = NULL;
    cJSON_ArrayForEach(o, online) {
      if (!cJSON_IsString(o) || !o->valuestring[0]) continue;
      const char *id = o->valuestring;
      if (strcmp(id, self) == 0) { cJSON_AddItemToObject(data, id, empty_trends()); continue; }
      cJSON *t = read_worker_trends(id);
      if (t) cJSON_AddItemToObject(data, id, t);
    }
    cJSON_Delete(online);
  } else if (strcmp(wid, self) == 0) {
    data = empty_trends(); // 指名本端
  } else {
    cJSON *t = read_worker_trends(wid);
    data = t ? t : cJSON_CreateNull(); // 远端无快照 → null
  }

  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_worker_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const char *base = "/monitor/worker";
  size_t blen = strlen(base);
  int is_worker = strcmp(p, base) == 0 || strncmp(p, "/monitor/worker/", 16) == 0;
  if (!is_worker) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  // 全部端点需登录态：先跑 JWT 守卫
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen; // "" | "/list" | "/metrics"

  if (strcmp(m, "GET") == 0 && strcmp(rest, "/list") == 0) return do_worker_list(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/metrics") == 0) return do_worker_metrics(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/trends") == 0) return do_worker_trends(conn, ctx);

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
