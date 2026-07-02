// Cron 调度线程（pthread 60s tick）+ handler 注册表
// 跨后端契约（逐字对齐 NestJS mon_job.service.ts / Go job_service.go）：
//   每 60s tick 查 status='0' 任务 → 对每任务算 dueMinuteBuckets（misfire 1/2/3）
//   → 抢分钟桶锁 qadmin:lock:cron:{jobId}:{bucket} SET NX PX90000 → 本端有该 handler 才执行
//   handler 未注册则跳过（交给实现了的后端）；内置 'demo' handler
//   并发禁止(concurrent='1')时抢运行锁 qadmin:lock:cron:running:{jobId} PX3600000
#ifndef QADMIN_CRON_H
#define QADMIN_CRON_H

// handler 执行函数：返回 0 成功，非 0 失败
typedef int (*cron_handler_fn)(void);

// 注册命名 handler（invoke_target → 执行函数）。启动装配期调用
void cron_register_handler(const char *name, cron_handler_fn fn);

// 手动执行一次（不抢分钟桶锁；禁止并发仍受运行锁约束）
// 返回 0 成功；-1 handler 未注册；-2 因禁止并发被跳过；其它为执行错误
int cron_run_once(long job_id);

// 启动调度线程（detached）。进程启动时调用一次（main.c）
void cron_start(void);

#endif
