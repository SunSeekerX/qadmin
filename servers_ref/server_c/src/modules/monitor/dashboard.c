// monitor 仪表盘聚合端点 GET /monitor/dashboard（单接口聚合）
// 逐字对齐 NestJS mon_dashboard.controller.ts：逐子系统容错降级，单子系统异常不拖垮整个面板
//   server : 复用 mon_server_build_info（cpu/mem/sys/sysFiles/node）
//   mysql  : db_monitor_mysql_status_json
//   redis  : INFO + DBSIZE 解析（dbSize/commandStats/info），对齐 mon_dashboard.service.getRedisInfo
//   clickhouse: server_c 无 CH 客户端 → 恒 connected:false 占位（弱依赖，对齐 NestJS safe fallback）
//   process: 进程内存/uptime 简表（server_c 无 V8/事件循环指标，给可得字段，其余 0）
//   cluster: 复用 mon_worker_build_metrics（在线 worker 聚合）
// 路由经 register_dashboard_routes 统一接入 router.c（内部跑 auth_guard + monitor:dashboard:query）
#include "handlers.h"
#include "modules/monitor/worker_stream.h"
#include "common/authz.h"
#include "modules/monitor/mon_server.h"
#include "modules/monitor/mon_worker.h"
#include "modules/monitor/db_monitor.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/http.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// 进程启动时刻（process.uptime 用）
static time_t g_dash_start;
__attribute__((constructor)) static void dash_record_start(void) { g_dash_start = time(NULL); }

// 取 Redis INFO 文本中某 key 的值（行 "key:value"）。命中写入 out 返回 true
static bool info_get(const char *info, const char *key, char *out, int size) {
  // 行首匹配 "key:"，防 used_memory 命中 used_memory_human
  size_t klen = strlen(key);
  const char *p = info;
  while (p && *p) {
    const char *line = p;
    if (strncmp(line, key, klen) == 0 && line[klen] == ':') {
      const char *v = line + klen + 1;
      int i = 0;
      while (v[i] && v[i] != '\r' && v[i] != '\n' && i < size - 1) { out[i] = v[i]; i++; }
      out[i] = '\0';
      return true;
    }
    p = strchr(p, '\n');
    if (p) p++;
  }
  out[0] = '\0';
  return false;
}

static long info_get_long(const char *info, const char *key) {
  char buf[64];
  if (info_get(info, key, buf, sizeof(buf))) return atol(buf);
  return 0;
}

// 构建 redis 卡片（dbSize/commandStats/info），对齐 mon_dashboard.service.getRedisInfo
static cJSON *build_redis(void) {
  cJSON *o = cJSON_CreateObject();
  char *info = redis_info(NULL);
  long dbsize = redis_dbsize();
  cJSON_AddNumberToObject(o, "dbSize", (double)dbsize);

  cJSON *stats = cJSON_CreateArray();
  cJSON *hit = cJSON_CreateObject();
  cJSON_AddStringToObject(hit, "name", "命中成功");
  cJSON_AddNumberToObject(hit, "value", (double)(info ? info_get_long(info, "keyspace_hits") : 0));
  cJSON_AddItemToArray(stats, hit);
  cJSON *miss = cJSON_CreateObject();
  cJSON_AddStringToObject(miss, "name", "命中失败");
  cJSON_AddNumberToObject(miss, "value", (double)(info ? info_get_long(info, "keyspace_misses") : 0));
  cJSON_AddItemToArray(stats, miss);
  cJSON_AddItemToObject(o, "commandStats", stats);

  cJSON *d = cJSON_CreateObject();
  char buf[128];
  const char *keys[] = {
    "redis_version", "redis_mode", "tcp_port", "connected_clients", "uptime_in_days",
    "used_memory_human", "used_cpu_user_children", "aof_enabled", "rdb_last_bgsave_status",
    "instantaneous_input_kbps", "instantaneous_output_kbps", NULL
  };
  for (int i = 0; keys[i]; i++) {
    if (info && info_get(info, keys[i], buf, sizeof(buf))) cJSON_AddStringToObject(d, keys[i], buf);
    else cJSON_AddStringToObject(d, keys[i], "");
  }
  // maxmemory_human 缺省 "0B"
  if (info && info_get(info, "maxmemory_human", buf, sizeof(buf)) && buf[0])
    cJSON_AddStringToObject(d, "maxmemory_human", buf);
  else cJSON_AddStringToObject(d, "maxmemory_human", "0B");
  cJSON_AddItemToObject(o, "info", d);

  if (info) free(info);
  return o;
}

// clickhouse 占位：server_c 无 CH 客户端，恒 connected:false（弱依赖，对齐 NestJS safe fallback 形态）
static cJSON *build_clickhouse(void) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "connected", false);
  cJSON_AddStringToObject(o, "version", "");
  cJSON_AddStringToObject(o, "database", "");
  cJSON_AddStringToObject(o, "uptime", "");
  cJSON_AddNumberToObject(o, "tableCount", 0);
  cJSON_AddNumberToObject(o, "totalRows", 0);
  cJSON_AddNumberToObject(o, "totalBytes", 0);
  cJSON_AddItemToObject(o, "topTables", cJSON_CreateArray());
  return o;
}

// 读进程常驻内存字节（/proc/self/statm 第二字段=resident pages × page size）。失败返回 0
static long read_rss(void) {
  FILE *f = fopen("/proc/self/statm", "r");
  if (!f) return 0;
  long size_pages = 0, resident_pages = 0;
  int got = fscanf(f, "%ld %ld", &size_pages, &resident_pages);
  fclose(f);
  if (got < 2) return 0;
  return resident_pages * sysconf(_SC_PAGESIZE);
}

// process 卡片：server_c 单进程，给可得字段（uptime/rss），无 V8 堆指标的置 0
static cJSON *build_process(void) {
  cJSON *o = cJSON_CreateObject();
  long uptime = (long)(time(NULL) - g_dash_start);
  if (uptime < 0) uptime = 0;
  cJSON_AddNumberToObject(o, "uptime", (double)uptime);
  cJSON_AddNumberToObject(o, "handles", 0);
  cJSON *mem = cJSON_CreateObject();
  cJSON_AddNumberToObject(mem, "rss", (double)read_rss());
  cJSON_AddNumberToObject(mem, "heapUsed", 0);
  cJSON_AddNumberToObject(mem, "heapTotal", 0);
  cJSON_AddItemToObject(o, "memory", mem);
  return o;
}

// GET /monitor/dashboard
static enum MHD_Result do_dashboard(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *perm = "monitor:dashboard:query";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *data = cJSON_CreateObject();
  // server（cpu/mem/sys/sysFiles/node）
  cJSON_AddItemToObject(data, "server", mon_server_build_info());

  // mysql
  char *mysql_json = db_monitor_mysql_status_json();
  cJSON *mysql = mysql_json ? cJSON_Parse(mysql_json) : NULL;
  free(mysql_json);
  cJSON_AddItemToObject(data, "mysql", mysql ? mysql : cJSON_CreateObject());

  // redis / clickhouse / process / cluster
  cJSON_AddItemToObject(data, "redis", build_redis());
  cJSON_AddItemToObject(data, "clickhouse", build_clickhouse());
  cJSON_AddItemToObject(data, "process", build_process());
  cJSON_AddItemToObject(data, "cluster", mon_worker_build_metrics());

  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_dashboard_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;

  const bool worker_stream = strcmp(p, "/monitor/dashboard/worker-stream") == 0;
  if (strcmp(p, "/monitor/dashboard") != 0 && !worker_stream) return MHD_NO;

  *matched = true;
  const char *lang = ctx->accept_language;

  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  if (strcmp(m, "GET") == 0 && worker_stream) {
    const char *permission = "monitor:resource:list";
    const char *error = authz_require(ctx, &permission, 1, AUTHZ_OR);
    if (error) return http_send_biz_error(conn, lang, error);
    return worker_stream_response(conn, ctx);
  }
  if (strcmp(m, "GET") == 0) return do_dashboard(conn, ctx);
  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
