// 性能诊断端点 + CPU 采样指令总线。对齐 NestJS mon_diagnostics.controller.ts / mon_diag.controller.ts
//   / mon_diag_profile_bus.service.ts / mon_diagnostics.service.ts（仅总线与 Key 管理部分）
//
// C 端不支持真实 CPU 采样（V8/pprof 专属，lang='c' 不在 PROFILEABLE_LANGS=[nestjs,go,rust]）：
//   - 作为采样发起方 dispatch：对非 profileable 目标（含自身）直接返回 {error:'{lang} 暂不支持采样'}
//   - 作为被采样目标：订阅 qadmin:diag:profile:cmd 总线，收到针对自己的指令时
//     写回 {workerId,lang:'c',error:'c 暂不支持采样'} 到 result key EX120（让发起方拿到结果不空等）
//
// 端点：
//   管理端（JWT + admin 角色 + monitor:diagnostics:list）：
//     GET  /monitor/diagnostics/cpu-profile?seconds&top&format&worker  → dispatch（C 自身/非 profileable 返不支持）
//     GET  /monitor/diagnostics/workers                               → 在线 worker 列表
//     GET  /monitor/diagnostics/realtime                             → 实时指标（C 无 ELU，给基础进程信息）
//     GET  /monitor/diagnostics/report                               → 综合报告（基础信息聚合）
//     GET  /monitor/diagnostics/diag-key                             → 取诊断 Key
//     POST /monitor/diagnostics/diag-key/regenerate                  → 生成/重置诊断 Key
//   公开端（X-Diag-Key 头 + MON_DIAG_PUBLIC_ENABLED 开关）：
//     GET  /monitor/diag/index | /monitor/diag/realtime | /monitor/diag/report
#include "handlers.h"
#include "common/authz.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/http.h"
#include "common/env.h"
#include "worker/worker.h"
#include "modules/monitor/db_diag.h"

#include <microhttpd.h>
#include <cjson/cJSON.h>
#include <hiredis/hiredis.h>
#include <openssl/rand.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// 可采样语言（对齐 NestJS PROFILEABLE_LANGS）。C 不在其中
static bool is_profileable(const char *lang) {
  if (!lang) return false;
  return strcmp(lang, "nestjs") == 0 || strcmp(lang, "go") == 0 || strcmp(lang, "rust") == 0;
}

// 公开诊断端点限流（对齐 NestJS mon_diag.controller.ts）
//   index/realtime: 30 次/分钟
//   report: 10 次/分钟
#define DIAG_PUBLIC_LIMIT_INDEX 30
#define DIAG_PUBLIC_LIMIT_REALTIME 30
#define DIAG_PUBLIC_LIMIT_REPORT 10
#define DIAG_PUBLIC_TTL_SEC 60

// 取查询参数（缺失返回 NULL）
static const char *qp(struct MHD_Connection *conn, const char *key) {
  return MHD_lookup_connection_value(conn, MHD_GET_ARGUMENT_KIND, key);
}

// clamp(parseInt(v)||def, lo, hi)
static int clamp_int(const char *v, int def, int lo, int hi) {
  int n = (v && v[0]) ? atoi(v) : 0;
  if (n == 0) n = def;
  if (n < lo) n = lo;
  if (n > hi) n = hi;
  return n;
}

// requestId = "{workerId}_{16hex}"（对齐 NestJS randomBytes(8).toString('hex')）
static void gen_request_id(char *out, int size) {
  unsigned char rb[8];
  if (RAND_bytes(rb, sizeof(rb)) != 1) {
    // 退化：用时间 + pid 兜底（仅唯一性，不涉安全）
    snprintf(out, size, "%s_%ld%d", worker_id(), (long)time(NULL), (int)getpid());
    return;
  }
  char hex[17];
  for (int i = 0; i < 8; i++) snprintf(hex + i * 2, 3, "%02x", rb[i]);
  snprintf(out, size, "%s_%s", worker_id(), hex);
}

// ========== 在线 worker 列表（diag 共用：返回 [{id,lang,pid,hostname,startedAt}]）==========
// 与 worker.c build_worker_list 同口径（HGETALL + 心跳存活判定），此处独立实现避免跨文件依赖
static cJSON *diag_worker_list(void) {
  int n = 0;
  char **kv = redis_hgetall(RK_WORKERS, &n);
  cJSON *list = cJSON_CreateArray();
  char keybuf[300];
  for (int i = 0; i + 1 < n; i += 2) {
    const char *wid = kv[i];
    const char *json = kv[i + 1];
    if (!redis_exists(rk_worker_heartbeat(keybuf, sizeof(keybuf), wid))) continue; // 仅在线
    cJSON *info = cJSON_Parse(json); // 反序列化边界，防损坏 JSON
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
  redis_free_array(kv, n);
  return list;
}

// 在 worker 列表里找指定 id 的 lang（找到写入 lang_out 返 true）
static bool find_worker_lang(cJSON *workers, const char *id, char *lang_out, int size) {
  cJSON *w = NULL;
  cJSON_ArrayForEach(w, workers) {
    cJSON *wid = cJSON_GetObjectItem(w, "id");
    if (cJSON_IsString(wid) && strcmp(wid->valuestring, id) == 0) {
      cJSON *lang = cJSON_GetObjectItem(w, "lang");
      snprintf(lang_out, size, "%s", (cJSON_IsString(lang) && lang->valuestring) ? lang->valuestring : "");
      return true;
    }
  }
  return false;
}

static enum MHD_Result public_diag_throttle(struct MHD_Connection *conn, http_ctx_t *ctx, const char *scope, int limit) {
  char key[256];
  long hits = redis_incr(rk_admin_throttle(key, sizeof(key), scope, ctx->client_ip ? ctx->client_ip : "unknown"));
  if (hits == 1) redis_expire(key, DIAG_PUBLIC_TTL_SEC);
  if (hits > limit) return http_send_error_status(conn, 429, 429, "请求过于频繁");
  return MHD_NO;
}

// 广播采样指令到总线（对齐 NestJS publishCommand）
static void publish_command(const char *request_id, cJSON *targets, int seconds, int top, bool raw) {
  cJSON *cmd = cJSON_CreateObject();
  cJSON_AddStringToObject(cmd, "requestId", request_id);
  cJSON_AddItemToObject(cmd, "targets", cJSON_Duplicate(targets, 1));
  cJSON_AddNumberToObject(cmd, "seconds", seconds);
  cJSON_AddNumberToObject(cmd, "top", top);
  cJSON_AddBoolToObject(cmd, "raw", raw);
  cJSON_AddStringToObject(cmd, "wid", worker_id());
  char *json = cJSON_PrintUnformatted(cmd);
  redis_publish(RK_DIAG_PROFILE_CMD_CHANNEL, json);
  free(json);
  cJSON_Delete(cmd);
}

// 轮询结果 key 取回采样结果（对齐 NestJS awaitResult）。返回 cJSON（调用方挂入父对象/Delete）
static cJSON *await_result(const char *request_id, const char *worker_id_target, int seconds) {
  char keybuf[300];
  rk_diag_profile_result(keybuf, sizeof(keybuf), request_id, worker_id_target);
  long deadline_ms = (long)time(NULL) * 1000 + (long)seconds * 1000 + 10000;
  while ((long)time(NULL) * 1000 < deadline_ms) {
    char *json = redis_get(keybuf);
    if (json) {
      redis_del(keybuf);
      cJSON *parsed = cJSON_Parse(json);
      free(json);
      if (parsed) return parsed;
      break;
    }
    usleep(250 * 1000); // 250ms
  }
  cJSON *miss = cJSON_CreateObject();
  cJSON_AddStringToObject(miss, "workerId", worker_id_target);
  cJSON_AddStringToObject(miss, "error", "worker 未响应（可能离线、繁忙或不支持采样）");
  return miss;
}

// 不支持采样的结果对象 {workerId,lang,error:'{lang} 暂不支持采样'}
static cJSON *unsupported_result(const char *wid, const char *lang) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "workerId", wid);
  if (lang && lang[0]) cJSON_AddStringToObject(o, "lang", lang);
  char msg[64];
  snprintf(msg, sizeof(msg), "%s 暂不支持采样", (lang && lang[0]) ? lang : "c");
  cJSON_AddStringToObject(o, "error", msg);
  return o;
}

// dispatch（对齐 NestJS MonDiagProfileBusService.dispatch）。返回 data cJSON（调用方 Delete）
static cJSON *dispatch_profile(const char *target, int seconds, int top, bool raw) {
  // 无目标：本端采样 → C 不支持
  if (!target || !target[0]) return unsupported_result(worker_id(), "c");

  cJSON *workers = diag_worker_list();

  if (strcmp(target, "all") == 0) {
    // 对 profileable 目标发指令，其余直接返回不支持
    char request_id[300];
    gen_request_id(request_id, sizeof(request_id));
    cJSON *profileable = cJSON_CreateArray();
    cJSON *w = NULL;
    cJSON_ArrayForEach(w, workers) {
      cJSON *lang = cJSON_GetObjectItem(w, "lang");
      cJSON *id = cJSON_GetObjectItem(w, "id");
      if (cJSON_IsString(lang) && cJSON_IsString(id) && is_profileable(lang->valuestring)) {
        cJSON_AddItemToArray(profileable, cJSON_CreateString(id->valuestring));
      }
    }
    if (cJSON_GetArraySize(profileable) > 0) publish_command(request_id, profileable, seconds, top, raw);
    cJSON_Delete(profileable);

    cJSON *results = cJSON_CreateArray();
    cJSON_ArrayForEach(w, workers) {
      cJSON *lang = cJSON_GetObjectItem(w, "lang");
      cJSON *id = cJSON_GetObjectItem(w, "id");
      const char *wid = cJSON_IsString(id) ? id->valuestring : "";
      const char *wlang = cJSON_IsString(lang) ? lang->valuestring : "";
      if (is_profileable(wlang)) cJSON_AddItemToArray(results, await_result(request_id, wid, seconds));
      else cJSON_AddItemToArray(results, unsupported_result(wid, wlang));
    }
    cJSON_Delete(workers);
    cJSON *data = cJSON_CreateObject();
    cJSON_AddItemToObject(data, "results", results);
    return data;
  }

  // 指定目标
  char tlang[32];
  if (!find_worker_lang(workers, target, tlang, sizeof(tlang))) {
    cJSON_Delete(workers);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "workerId", target);
    cJSON_AddStringToObject(o, "error", "worker 不在线");
    return o;
  }
  cJSON_Delete(workers);
  if (!is_profileable(tlang)) return unsupported_result(target, tlang);

  char request_id[300];
  gen_request_id(request_id, sizeof(request_id));
  cJSON *targets = cJSON_CreateArray();
  cJSON_AddItemToArray(targets, cJSON_CreateString(target));
  publish_command(request_id, targets, seconds, top, raw);
  cJSON_Delete(targets);
  return await_result(request_id, target, seconds);
}

// 解析 /proc/self/stat：cpu_ticks=utime+stime；start_ticks=starttime(field22，可传 NULL)。失败返回 false
// comm 字段(field2)可能含空格/括号，从最后一个 ')' 之后再按空格切才安全
static bool read_proc_self_stat(long *cpu_ticks, long *start_ticks) {
  FILE *f = fopen("/proc/self/stat", "r");
  if (!f) return false;
  char buf[2048];
  size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  if (n == 0) return false;
  buf[n] = '\0';
  char *p = strrchr(buf, ')');
  if (!p) return false;
  p++;
  long vals[24];
  int cnt = 0;
  for (char *tok = strtok(p, " "); tok && cnt < 24; tok = strtok(NULL, " ")) vals[cnt++] = atol(tok);
  // field3=state=vals[0]；utime=field14=vals[11]，stime=field15=vals[12]，starttime=field22=vals[19]
  if (cnt < 20) return false;
  *cpu_ticks = vals[11] + vals[12];
  if (start_ticks) *start_ticks = vals[19];
  return true;
}

// 进程 RSS 字节（读 /proc/self/status VmRSS，单位 kB）。失败返回 0
static long read_rss_bytes(void) {
  FILE *f = fopen("/proc/self/status", "r");
  if (!f) return 0;
  char line[256];
  long kb = 0;
  while (fgets(line, sizeof(line), f)) {
    if (strncmp(line, "VmRSS:", 6) == 0) { kb = atol(line + 6); break; }
  }
  fclose(f);
  return kb * 1024;
}

// 系统 uptime 秒（/proc/uptime 第一字段）。失败返回 0
static double read_sys_uptime(void) {
  FILE *f = fopen("/proc/uptime", "r");
  if (!f) return 0;
  double up = 0;
  if (fscanf(f, "%lf", &up) != 1) up = 0;
  fclose(f);
  return up;
}

// 基础进程信息（realtime/report 共用，对齐 Go GetRealtimeStats）：
//   1 秒窗口测 cpuPercent（/proc/self/stat utime+stime）、memory.rss（/proc/self/status VmRSS）、
//   uptimeSec（/proc/uptime - 进程 starttime/clk_tck）。C 无事件循环，eventLoopUtilization 固定 null
static cJSON *basic_stats(void) {
  long clk = sysconf(_SC_CLK_TCK);
  if (clk <= 0) clk = 100;

  long cpu0 = 0;
  bool have0 = read_proc_self_stat(&cpu0, NULL);
  struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
  usleep(1000 * 1000); // 1 秒采样窗口
  long cpu1 = 0, start1 = 0;
  bool have1 = read_proc_self_stat(&cpu1, &start1);
  struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);

  double elapsed_sec = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
  double cpu_percent = 0;
  if (have0 && have1 && elapsed_sec > 0) {
    double cpu_sec = (double)(cpu1 - cpu0) / (double)clk;
    cpu_percent = cpu_sec / elapsed_sec * 100;
  }
  cpu_percent = (double)((long)(cpu_percent * 10 + 0.5)) / 10.0; // 保留 1 位小数（无 libm，手动）

  long uptime_sec = 0;
  double sys_uptime = read_sys_uptime();
  if (have1 && sys_uptime > 0) {
    long ut = (long)(sys_uptime - (double)start1 / (double)clk);
    uptime_sec = ut > 0 ? ut : 0;
  }

  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "workerId", worker_id());
  cJSON_AddNumberToObject(o, "pid", (double)getpid());
  cJSON_AddNumberToObject(o, "uptimeSec", (double)uptime_sec);
  cJSON_AddNumberToObject(o, "cpuPercent", cpu_percent);
  cJSON_AddNullToObject(o, "eventLoopUtilization"); // C 无事件循环（对齐 Go 固定 null）
  cJSON *mem = cJSON_CreateObject(); // 前端依赖 memory 对象；C 无 heap 概念，仅给 rss
  cJSON_AddNumberToObject(mem, "rss", (double)read_rss_bytes());
  cJSON_AddItemToObject(o, "memory", mem);
  cJSON_AddStringToObject(o, "note", "C 端不支持函数级 CPU 采样（lang=c 不在 PROFILEABLE_LANGS）");
  return o;
}

// Redis 慢日志（SLOWLOG GET count，对齐 NestJS getRedisSlowLog）。返回 cJSON 数组（调用方挂入父对象）
//   每项 {id,timestamp,durationUs,command}。失败/异常返回空数组（不阻断报告）
//   redis.h 未暴露 SLOWLOG，且不可改 redis.c：复用 bus_loop 同款短连接（report 为低频管理端点）
static cJSON *redis_slowlog(int count) {
  cJSON *arr = cJSON_CreateArray();
  struct timeval tv = { 2, 0 };
  redisContext *c = redisConnectWithTimeout(g_env.redis_host, g_env.redis_port, tv);
  if (c == NULL || c->err) {
    fprintf(stderr, "[diag] SLOWLOG 连接失败: %s\n", c ? c->errstr : "alloc 失败");
    if (c) redisFree(c);
    return arr;
  }
  if (g_env.redis_password && g_env.redis_password[0]) {
    redisReply *r = redisCommand(c, "AUTH %s", g_env.redis_password);
    if (r) freeReplyObject(r);
  }
  redisReply *sel = redisCommand(c, "SELECT %d", g_env.redis_db);
  if (sel) freeReplyObject(sel);

  redisReply *reply = redisCommand(c, "SLOWLOG GET %d", count);
  if (reply && reply->type == REDIS_REPLY_ARRAY) {
    for (size_t i = 0; i < reply->elements; i++) {
      redisReply *entry = reply->element[i];
      if (!entry || entry->type != REDIS_REPLY_ARRAY || entry->elements < 4) continue;
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", (double)entry->element[0]->integer);
      cJSON_AddNumberToObject(o, "timestamp", (double)entry->element[1]->integer);
      cJSON_AddNumberToObject(o, "durationUs", (double)entry->element[2]->integer);
      // command = element[3]（命令各 token）join ' '
      char cmdbuf[1024];
      cmdbuf[0] = '\0';
      size_t off = 0;
      redisReply *cmd = entry->element[3];
      if (cmd && cmd->type == REDIS_REPLY_ARRAY) {
        for (size_t j = 0; j < cmd->elements && off < sizeof(cmdbuf) - 1; j++) {
          redisReply *a = cmd->element[j];
          const char *s = (a && a->str) ? a->str : "";
          int w = snprintf(cmdbuf + off, sizeof(cmdbuf) - off, "%s%s", j ? " " : "", s);
          if (w < 0) break;
          off += (size_t)w;
        }
      }
      cJSON_AddStringToObject(o, "command", cmdbuf);
      cJSON_AddItemToArray(arr, o);
    }
  }
  if (reply) freeReplyObject(reply);
  redisFree(c);
  return arr;
}

// ========== 管理端端点 ==========

// 管理端守卫：auth_guard 已在 router 跑过；此处判 monitor:diagnostics:list + admin 角色（对齐 NestJS）
static const char *diag_admin_guard(http_ctx_t *ctx) {
  const char *perm = "monitor:diagnostics:list";
  const char *err = authz_require(ctx, &perm, 1, AUTHZ_OR);
  if (err) return err;
  return authz_require_admin_role(ctx);
}

static enum MHD_Result do_cpu_profile(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = diag_admin_guard(ctx);
  if (err) return http_send_biz_error(conn, lang, err);

  int seconds = clamp_int(qp(conn, "seconds"), 10, 1, 60);
  int top = clamp_int(qp(conn, "top"), 30, 1, 200);
  const char *format = qp(conn, "format");
  bool raw = format && strcmp(format, "raw") == 0;
  const char *worker = qp(conn, "worker");

  cJSON *data = dispatch_profile(worker, seconds, top, raw);
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

static enum MHD_Result do_workers(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = diag_admin_guard(ctx);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *list = diag_worker_list();
  char *djson = cJSON_PrintUnformatted(list);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(list);
  return ret;
}

static enum MHD_Result do_realtime(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = diag_admin_guard(ctx);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *data = basic_stats();
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

static enum MHD_Result do_report(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = diag_admin_guard(ctx);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *data = cJSON_CreateObject();
  char ts[32];
  time_t now = time(NULL);
  struct tm tmv; gmtime_r(&now, &tmv);
  strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", &tmv);
  cJSON_AddStringToObject(data, "generatedAt", ts);
  cJSON_AddItemToObject(data, "realtime", basic_stats());
  cJSON_AddItemToObject(data, "redisSlowLog", redis_slowlog(20));
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

static enum MHD_Result do_get_diag_key(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = diag_admin_guard(ctx);
  if (err) return http_send_biz_error(conn, lang, err);

  char key[256];
  db_diag_get_key(key, sizeof(key));
  cJSON *data = cJSON_CreateObject();
  if (key[0]) cJSON_AddStringToObject(data, "key", key);
  else cJSON_AddNullToObject(data, "key");
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

static enum MHD_Result do_regen_diag_key(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  const char *err = diag_admin_guard(ctx);
  if (err) return http_send_biz_error(conn, lang, err);

  // key = "diag_" + 48 hex（randomBytes(24)，对齐 NestJS/Go）
  unsigned char rb[24];
  char key[64] = "diag_";
  if (RAND_bytes(rb, sizeof(rb)) == 1) {
    for (int i = 0; i < 24; i++) snprintf(key + 5 + i * 2, 3, "%02x", rb[i]);
  }
  char by[64];
  authz_current_user_name(ctx, by, sizeof(by));
  db_diag_set_key(key, by);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "key", key);
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// ========== 公开端（X-Diag-Key）==========

// 校验诊断 Key：公开通道未开启 → NOT_FOUND（不暴露端点存在）；Key 无效/未配置 → SESSION_EXPIRED(401)
// 通过返回 NULL
static const char *assert_diag_key(struct MHD_Connection *conn) {
  if (!g_env.mon_diag_public_enabled) return "NOT_FOUND";
  const char *provided = MHD_lookup_connection_value(conn, MHD_HEADER_KIND, "X-Diag-Key");
  char expected[256];
  db_diag_get_key(expected, sizeof(expected));
  if (!expected[0] || !provided || strcmp(provided, expected) != 0) return "SESSION_EXPIRED";
  return NULL;
}

static enum MHD_Result do_public_index(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  enum MHD_Result limited = public_diag_throttle(conn, ctx, "diag_public_index", DIAG_PUBLIC_LIMIT_INDEX);
  if (limited != MHD_NO) return limited;
  const char *err = assert_diag_key(conn);
  if (err) return http_send_biz_error(conn, lang, err);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "service", "qadmin 系统性能诊断接口（C worker 进程内视角）");
  cJSON_AddStringToObject(data, "usage",
    "所有端点都在请求头带 X-Diag-Key:<诊断Key>。C 端不支持函数级 CPU 采样，仅提供基础进程信息");
  cJSON *eps = cJSON_CreateArray();
  cJSON *e1 = cJSON_CreateObject();
  cJSON_AddStringToObject(e1, "path", "report");
  cJSON_AddStringToObject(e1, "desc", "综合诊断报告(JSON)：基础进程信息");
  cJSON_AddItemToArray(eps, e1);
  cJSON *e2 = cJSON_CreateObject();
  cJSON_AddStringToObject(e2, "path", "realtime");
  cJSON_AddStringToObject(e2, "desc", "实时进程信息（C 无事件循环，eventLoopUtilization 固定 null）");
  cJSON_AddItemToArray(eps, e2);
  cJSON_AddItemToObject(data, "endpoints", eps);

  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

static enum MHD_Result do_public_realtime(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  enum MHD_Result limited = public_diag_throttle(conn, ctx, "diag_public_realtime", DIAG_PUBLIC_LIMIT_REALTIME);
  if (limited != MHD_NO) return limited;
  const char *err = assert_diag_key(conn);
  if (err) return http_send_biz_error(conn, lang, err);
  cJSON *data = basic_stats();
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

static enum MHD_Result do_public_report(struct MHD_Connection *conn, http_ctx_t *ctx) {
  const char *lang = ctx->accept_language;
  enum MHD_Result limited = public_diag_throttle(conn, ctx, "diag_public_report", DIAG_PUBLIC_LIMIT_REPORT);
  if (limited != MHD_NO) return limited;
  const char *err = assert_diag_key(conn);
  if (err) return http_send_biz_error(conn, lang, err);
  cJSON *data = cJSON_CreateObject();
  char ts[32];
  time_t now = time(NULL);
  struct tm tmv; gmtime_r(&now, &tmv);
  strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", &tmv);
  cJSON_AddStringToObject(data, "generatedAt", ts);
  cJSON_AddItemToObject(data, "realtime", basic_stats());
  cJSON_AddItemToObject(data, "redisSlowLog", redis_slowlog(20));
  char *djson = cJSON_PrintUnformatted(data);
  enum MHD_Result ret = http_send_ok(conn, lang, djson);
  free(djson);
  cJSON_Delete(data);
  return ret;
}

// ========== CPU 采样指令总线订阅（pthread + 独立阻塞订阅连接）==========
// 收到针对自己的指令时，因 C 不支持采样，写回 {workerId,lang:'c',error:'c 暂不支持采样'} 到 result key
static void handle_bus_command(const char *message) {
  cJSON *cmd = cJSON_Parse(message); // 总线消息是系统边界，防损坏 JSON
  if (!cmd) return;
  cJSON *targets = cJSON_GetObjectItem(cmd, "targets");
  cJSON *req = cJSON_GetObjectItem(cmd, "requestId");
  if (!cJSON_IsArray(targets) || !cJSON_IsString(req)) { cJSON_Delete(cmd); return; }

  // 仅当 targets 含本 worker 才响应
  bool for_me = false;
  cJSON *t = NULL;
  cJSON_ArrayForEach(t, targets) {
    if (cJSON_IsString(t) && strcmp(t->valuestring, worker_id()) == 0) { for_me = true; break; }
  }
  if (!for_me) { cJSON_Delete(cmd); return; }

  cJSON *result = unsupported_result(worker_id(), "c");
  char *rjson = cJSON_PrintUnformatted(result);
  char keybuf[300];
  rk_diag_profile_result(keybuf, sizeof(keybuf), req->valuestring, worker_id());
  redis_set_ex(keybuf, rjson, RK_TTL_DIAG_PROFILE_RESULT);
  free(rjson);
  cJSON_Delete(result);
  cJSON_Delete(cmd);
}

// 独立阻塞订阅连接（hiredis 同步 SUBSCRIBE 循环）。与全局命令连接分离，互不阻塞
static void *bus_loop(void *arg) {
  (void)arg;
  for (;;) {
    struct timeval tv = { 2, 0 };
    redisContext *c = redisConnectWithTimeout(g_env.redis_host, g_env.redis_port, tv);
    if (c == NULL || c->err) {
      fprintf(stderr, "[diag-bus] 订阅连接失败，5s 后重试\n");
      if (c) redisFree(c);
      sleep(5);
      continue;
    }
    if (g_env.redis_password && g_env.redis_password[0]) {
      redisReply *r = redisCommand(c, "AUTH %s", g_env.redis_password);
      if (r) freeReplyObject(r);
    }
    redisReply *sel = redisCommand(c, "SELECT %d", g_env.redis_db);
    if (sel) freeReplyObject(sel);
    redisReply *sub = redisCommand(c, "SUBSCRIBE %s", RK_DIAG_PROFILE_CMD_CHANNEL);
    if (sub == NULL) { redisFree(c); sleep(5); continue; }
    freeReplyObject(sub);
    printf("[diag-bus] CPU 采样指令总线已订阅\n");

    // 阻塞读消息：["message", channel, payload]
    redisReply *reply = NULL;
    while (redisGetReply(c, (void **)&reply) == REDIS_OK) {
      if (reply && reply->type == REDIS_REPLY_ARRAY && reply->elements == 3 &&
          reply->element[0]->str && strcmp(reply->element[0]->str, "message") == 0 &&
          reply->element[2]->str) {
        handle_bus_command(reply->element[2]->str);
      }
      freeReplyObject(reply);
      reply = NULL;
    }
    // 断线：清理重连
    fprintf(stderr, "[diag-bus] 订阅连接断开，重连\n");
    redisFree(c);
    sleep(2);
  }
  return NULL;
}

void diag_bus_start(void) {
  pthread_t tid;
  if (pthread_create(&tid, NULL, bus_loop, NULL) == 0) {
    pthread_detach(tid);
  } else {
    fprintf(stderr, "[diag-bus] 订阅线程创建失败\n");
  }
}

// ========== 路由分发（主控在 router.c 调用）==========
enum MHD_Result register_diag_routes(struct MHD_Connection *conn, http_ctx_t *ctx, bool *matched) {
  const char *m = ctx->method;
  const char *p = ctx->path;
  *matched = false;
  const char *lang = ctx->accept_language;

  // 公开诊断端点（无 JWT 守卫，X-Diag-Key 校验）
  if (strncmp(p, "/monitor/diag/", 14) == 0) {
    *matched = true;
    const char *rest = p + 13; // "/index" | "/realtime" | "/report"
    if (strcmp(m, "GET") == 0 && strcmp(rest, "/index") == 0) return do_public_index(conn, ctx);
    if (strcmp(m, "GET") == 0 && strcmp(rest, "/realtime") == 0) return do_public_realtime(conn, ctx);
    if (strcmp(m, "GET") == 0 && strcmp(rest, "/report") == 0) return do_public_report(conn, ctx);
    return http_send_biz_error(conn, lang, "NOT_FOUND");
  }

  // 管理端诊断端点（JWT 守卫 + admin 角色）
  const char *base = "/monitor/diagnostics";
  size_t blen = strlen(base);
  int is_diag = strcmp(p, base) == 0 || strncmp(p, "/monitor/diagnostics/", 21) == 0;
  if (!is_diag) return MHD_NO;

  *matched = true;
  const char *gerr = auth_guard(ctx);
  if (gerr) return http_send_biz_error(conn, lang, gerr);

  const char *rest = p + blen;
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/cpu-profile") == 0) return do_cpu_profile(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/workers") == 0) return do_workers(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/realtime") == 0) return do_realtime(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/report") == 0) return do_report(conn, ctx);
  if (strcmp(m, "GET") == 0 && strcmp(rest, "/diag-key") == 0) return do_get_diag_key(conn, ctx);
  if (strcmp(m, "POST") == 0 && strcmp(rest, "/diag-key/regenerate") == 0) return do_regen_diag_key(conn, ctx);

  return http_send_biz_error(conn, lang, "NOT_FOUND");
}
