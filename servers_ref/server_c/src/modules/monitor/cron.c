// Cron 调度线程实现（cron.h 声明的落地）
// 逐字对齐 NestJS mon_job.service.ts（tick/dueMinuteBuckets/runJob/once）与 Go job_service.go
#include "modules/monitor/cron.h"
#include "common/cron_util.h"
#include "modules/monitor/db_job.h"
#include "common/redis.h"
#include "common/redis_keys.h"
#include "common/env.h"
#include "common/log.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// handler 注册表（启动期写一次，tick 只读，简单数组 + 锁）
#define MAX_HANDLERS 64
typedef struct {
  char name[128];
  cron_handler_fn fn;
} handler_entry_t;

static handler_entry_t g_handlers[MAX_HANDLERS];
static int g_handler_count = 0;
static pthread_mutex_t g_handler_lock = PTHREAD_MUTEX_INITIALIZER;

// misfire 补偿最多回溯 7 天，防 lastTick 损坏导致海量空转（对齐 Go jobMaxBackfillMins）
#define MAX_BACKFILL_MINS (7 * 24 * 60)
#define MAX_ENABLED_JOBS 256
#define MAX_BUCKETS 1024

void cron_register_handler(const char *name, cron_handler_fn fn) {
  pthread_mutex_lock(&g_handler_lock);
  // 同名覆盖
  for (int i = 0; i < g_handler_count; i++) {
    if (strcmp(g_handlers[i].name, name) == 0) {
      g_handlers[i].fn = fn;
      pthread_mutex_unlock(&g_handler_lock);
      return;
    }
  }
  if (g_handler_count < MAX_HANDLERS) {
    snprintf(g_handlers[g_handler_count].name, sizeof(g_handlers[g_handler_count].name), "%s", name);
    g_handlers[g_handler_count].fn = fn;
    g_handler_count++;
  }
  pthread_mutex_unlock(&g_handler_lock);
}

static cron_handler_fn get_handler(const char *name) {
  pthread_mutex_lock(&g_handler_lock);
  cron_handler_fn fn = NULL;
  for (int i = 0; i < g_handler_count; i++) {
    if (strcmp(g_handlers[i].name, name) == 0) { fn = g_handlers[i].fn; break; }
  }
  pthread_mutex_unlock(&g_handler_lock);
  return fn;
}

// ===== 内置 demo handler（纯演示 sleep 10s，对齐 NestJS / Go demo）=====
static int demo_handler(void) {
  time_t now = time(NULL);
  struct tm tmv;
  gmtime_r(&now, &tmv);
  char ts[32];
  strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", &tmv);
  log_info("cron", "demo 定时任务执行 %s", ts);
  sleep(10);
  return 0;
}

// 空策略默认 '3'（放弃执行）
static const char *misfire_or_default(const char *p) {
  return (p && p[0]) ? p : "3";
}

// 返回本轮应执行的 minute buckets 写入 out（最多 max），返回数量
// 3=仅当前分钟；2=补最近一个漏跑；1=补齐上轮 tick 后所有漏跑窗口（对齐 NestJS dueMinuteBuckets）
static int due_minute_buckets(long job_id, const char *expr, long current_minute,
                              const char *misfire, long *out, int max) {
  char expr5[256];
  cron_normalize(expr, expr5, sizeof(expr5));

  char keybuf[256];
  char *stored = redis_get(rk_cron_last_tick_minute(keybuf, sizeof(keybuf), job_id));
  long last_tick = -1;
  if (stored) {
    // 仅纯数字才采纳（损坏值忽略）
    int digits = 1;
    for (const char *p = stored; *p; p++) if (*p < '0' || *p > '9') { digits = 0; break; }
    if (digits && stored[0]) last_tick = atol(stored);
    free(stored);
  }

  long start_minute = current_minute;
  if (last_tick >= 0) {
    start_minute = last_tick + 1;
    if (start_minute < 0) start_minute = 0;
    long floor = current_minute - MAX_BACKFILL_MINS;
    if (start_minute < floor) start_minute = floor;  // 安全边界
  }

  // 收集漏跑窗口
  long missed[MAX_BUCKETS];
  int missed_n = 0;
  for (long bucket = start_minute; bucket < current_minute && missed_n < MAX_BUCKETS; bucket++) {
    if (cron_matches_minute(expr5, (time_t)(bucket * 60 + 59), g_env.biz_timezone)) {
      missed[missed_n++] = bucket;
    }
  }
  int current_due = cron_matches_minute(expr5, (time_t)(current_minute * 60 + 59), g_env.biz_timezone);

  int n = 0;
  if (strcmp(misfire, "1") == 0) {
    for (int i = 0; i < missed_n && n < max; i++) out[n++] = missed[i];
    if (current_due && n < max) out[n++] = current_minute;
  } else if (strcmp(misfire, "2") == 0) {
    if (missed_n > 0) { if (n < max) out[n++] = missed[missed_n - 1]; }
    else if (current_due && n < max) out[n++] = current_minute;
  } else {  // "3"
    if (current_due && n < max) out[n++] = current_minute;
  }
  return n;
}

// 执行任务并记录调度日志（对齐 NestJS runJob）
// 返回 1=已执行（写日志）；0=因禁止并发被跳过（不写日志）
static int run_job(const mon_job_row_t *job, cron_handler_fn handler) {
  int exec_err = 0;
  int executed = 1;

  if (strcmp(job->concurrent, "1") == 0) {
    // 禁止并发：抢运行锁，正在运行则跳过（对齐 NestJS withLock(runLockKey)）
    char lockbuf[256];
    rk_cron_run_lock(lockbuf, sizeof(lockbuf), job->job_id);
    if (!redis_set_px_nx(lockbuf, "1", RK_CRON_RUN_LOCK_TTL_MS)) {
      return 0;  // 已在别处运行，跳过
    }
    exec_err = handler();
    redis_del(lockbuf);  // 持锁者执行完释放（仅持锁者会走到这里，plain DEL 安全）
  } else {
    // 允许并发：直接执行
    exec_err = handler();
  }

  if (exec_err) {
    char ex[128];
    snprintf(ex, sizeof(ex), "handler 返回错误码 %d", exec_err);
    db_result_t lr = db_job_add_log(job->job_name, job->job_group, job->invoke_target, "执行失败了", "1", ex);
    if (!lr.ok) log_error("cron", "写调度日志失败: %s", lr.err);
  } else {
    db_result_t lr = db_job_add_log(job->job_name, job->job_group, job->invoke_target, "执行成功", "0", "");
    if (!lr.ok) log_error("cron", "写调度日志失败: %s", lr.err);
  }
  (void)executed;
  return 1;
}

int cron_run_once(long job_id) {
  mon_job_row_t job;
  if (!db_job_one(job_id, &job)) return -1;
  cron_handler_fn handler = get_handler(job.invoke_target);
  if (!handler) return -1;
  int executed = run_job(&job, handler);
  if (!executed) return -2;
  return 0;
}

// 每分钟一次：到点的启用任务抢分布式锁，跨后端恰好执行一次
static void tick(void) {
  long current_minute = (long)(time(NULL) / 60);
  mon_job_row_t jobs[MAX_ENABLED_JOBS];
  int njobs = db_job_list_enabled(jobs, MAX_ENABLED_JOBS);

  for (int i = 0; i < njobs; i++) {
    mon_job_row_t *job = &jobs[i];
    long buckets[MAX_BUCKETS];
    int nb = due_minute_buckets(job->job_id, job->cron_expression, current_minute,
                                misfire_or_default(job->misfire_policy), buckets, MAX_BUCKETS);
    if (nb == 0) continue;
    cron_handler_fn handler = get_handler(job->invoke_target);
    if (!handler) continue;  // 本端未实现该 handler，交给实现了的后端

    for (int b = 0; b < nb; b++) {
      // 锁 key = qadmin:lock:cron:{jobId}:{minuteBucket}，SET NX PX 90000，不释放靠 TTL 过期
      char lockbuf[256];
      rk_cron_window_lock(lockbuf, sizeof(lockbuf), job->job_id, buckets[b]);
      if (!redis_set_px_nx(lockbuf, "1", RK_CRON_WINDOW_LOCK_TTL_MS)) continue;
      run_job(job, handler);
    }
    // lastTickMinute（本端 misfire 补偿用，无 TTL）
    char keybuf[256], val[32];
    snprintf(val, sizeof(val), "%ld", current_minute);
    redis_set_ex(rk_cron_last_tick_minute(keybuf, sizeof(keybuf), job->job_id), val, 0);
  }
}

static void *cron_loop(void *arg) {
  (void)arg;
  // 对齐到下一分钟边界（缩小与 NestJS @Cron 的触发偏差）
  long now = (long)time(NULL);
  int wait = 60 - (int)(now % 60);
  if (wait > 0 && wait < 60) sleep(wait);
  for (;;) {
    tick();
    sleep(60);
  }
  return NULL;
}

void cron_start(void) {
  // 注册内置 demo handler
  cron_register_handler("demo", demo_handler);

  pthread_t tid;
  if (pthread_create(&tid, NULL, cron_loop, NULL) == 0) {
    pthread_detach(tid);
    log_info("cron", "定时任务调度已启动（60s tick）");
  } else {
    log_error("cron", "调度线程创建失败");
  }
}
