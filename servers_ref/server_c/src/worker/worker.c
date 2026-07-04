// Worker 注册与心跳实现。lang='c'，逐行对齐 PHP WorkerRegistry 的注册/心跳契约
#include "worker/worker.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/log.h"

#include <cjson/cJSON.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <limits.h>

static char g_worker_id[256];
static char g_hostname[128];
static int g_pid;
static char g_started_at[32];
static time_t g_start_time;

const char *worker_id(void) { return g_worker_id; }

// UTC ISO 时间串 yyyy-mm-ddThh:mm:ssZ（对齐 PHP gmdate）
static void utc_iso(char *out, int size) {
  time_t now = time(NULL);
  struct tm tm_utc;
  gmtime_r(&now, &tm_utc);
  strftime(out, size, "%Y-%m-%dT%H:%M:%SZ", &tm_utc);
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

// 写本端 process 快照供 dashboard 集群视图聚合（对齐 NestJS writeSnapshot）
// C 端无 V8/事件循环/GC 指标 → 给可得字段 rss/uptime/heap 等价 0（EL/GC 采样为 knownGap）
static void write_snapshot(void) {
  cJSON *m = cJSON_CreateObject();
  cJSON *mem = cJSON_CreateObject();
  cJSON_AddNumberToObject(mem, "rss", (double)read_rss());
  cJSON_AddNumberToObject(mem, "heapUsed", 0);
  cJSON_AddNumberToObject(mem, "heapTotal", 0);
  cJSON_AddItemToObject(m, "memory", mem);
  long uptime = (long)(time(NULL) - g_start_time);
  if (uptime < 0) uptime = 0;
  cJSON_AddNumberToObject(m, "uptime", (double)uptime);
  cJSON_AddNumberToObject(m, "handles", 0);
  char *json = cJSON_PrintUnformatted(m);
  char keybuf[300];
  redis_set_ex(rk_worker_snapshot(keybuf, sizeof(keybuf), g_worker_id, "process"), json, RK_TTL_SNAPSHOT_SEC);
  free(json);
  cJSON_Delete(m);
}

// 注册：写 qadmin:workers Hash + 心跳 key
static void worker_register(void) {
  cJSON *info = cJSON_CreateObject();
  cJSON_AddStringToObject(info, "lang", "c");
  cJSON_AddNumberToObject(info, "pid", g_pid);
  cJSON_AddStringToObject(info, "hostname", g_hostname);
  cJSON_AddStringToObject(info, "startedAt", g_started_at);
  char *json = cJSON_PrintUnformatted(info);
  redis_hset(RK_WORKERS, g_worker_id, json);
  char keybuf[300];
  redis_set_px(rk_worker_heartbeat(keybuf, sizeof(keybuf), g_worker_id), "1", RK_TTL_HEARTBEAT_MS);
  free(json);
  cJSON_Delete(info);
  write_snapshot();
}

// 心跳：续期心跳 key + 刷新 Hash（带 lastHeartbeat）
static void worker_heartbeat(void) {
  char keybuf[300];
  redis_set_px(rk_worker_heartbeat(keybuf, sizeof(keybuf), g_worker_id), "1", RK_TTL_HEARTBEAT_MS);
  char last[32];
  utc_iso(last, sizeof(last));
  cJSON *info = cJSON_CreateObject();
  cJSON_AddStringToObject(info, "lang", "c");
  cJSON_AddNumberToObject(info, "pid", g_pid);
  cJSON_AddStringToObject(info, "hostname", g_hostname);
  cJSON_AddStringToObject(info, "startedAt", g_started_at);
  cJSON_AddStringToObject(info, "lastHeartbeat", last);
  char *json = cJSON_PrintUnformatted(info);
  redis_hset(RK_WORKERS, g_worker_id, json);
  free(json);
  cJSON_Delete(info);
  write_snapshot();
}

// 僵尸清理：心跳 key 失效的 worker 从 Hash 摘除（惰性，跨语言通用）
static void cleanup_zombies(void) {
  // 骨架阶段省略 HGETALL 遍历清理（见 knownGaps），仅维护本端心跳
}

static void *heartbeat_loop(void *arg) {
  (void)arg;
  for (;;) {
    sleep(RK_HEARTBEAT_RENEW_SEC);
    worker_heartbeat();
    cleanup_zombies();
  }
  return NULL;
}

void worker_start(void) {
  if (gethostname(g_hostname, sizeof(g_hostname)) != 0) {
    strncpy(g_hostname, "unknown", sizeof(g_hostname) - 1);
  }
  g_pid = (int)getpid();
  snprintf(g_worker_id, sizeof(g_worker_id), "c_%s_%d", g_hostname, g_pid);
  utc_iso(g_started_at, sizeof(g_started_at));
  g_start_time = time(NULL);

  worker_register();
  log_info("worker", "注册完成: %s", g_worker_id);

  pthread_t tid;
  if (pthread_create(&tid, NULL, heartbeat_loop, NULL) == 0) {
    pthread_detach(tid);
  } else {
    log_error("worker", "心跳线程创建失败");
  }
}
