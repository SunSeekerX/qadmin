// 定时任务服务 — 逐字对齐 NestJS mon_job.service.ts + Go job_service.go
// 单例（控制器 CRUD + main.cc 每分钟 tick 共用，handler 注册表进程内唯一）
// 命门契约：每 60s tick 查启用任务 → dueMinuteBuckets → 抢分钟桶锁 qadmin:lock:cron:{jobId}:{bucket}
//   SET NX PX90000，不释放靠 TTL 过期；本端无该 handler 则跳过让给他端
// 禁止并发(concurrent='1')：抢运行锁 qadmin:lock:cron:running:{jobId} PX3600000，跑完 compare-and-del 释放
// misfirePolicy: '3'仅当前分钟(默认) '2'补最近一个漏跑 '1'补齐所有漏跑窗口
// lastTickMinute(本端 misfire 补偿): qadmin:cron:lastTickMinute:cpp:{jobId}
// 内置 'demo' handler(纯演示 sleep 10s)；invoke_target 未注册则新增/编辑校验失败

#pragma once

#include <json/json.h>

#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

class JobService {
 public:
  static JobService& instance() {
    static JobService inst;
    return inst;
  }

  // 注册命名 handler（启动装配期调用）
  void registerHandler(const std::string& name, std::function<void()> fn);

  // 每分钟 tick：到点的启用任务抢分布式锁，跨后端恰好执行一次（main.cc 60s 定时器调用）
  void tick();

  // ===== CRUD（控制器调用，body=前端 JSON）=====
  void addJob(const Json::Value& body, const std::string& userName);
  void updateJob(const Json::Value& body, const std::string& userName);
  Json::Value jobList(const std::string& jobName, const std::string& jobGroup, const std::string& status, long skip,
                      long take);
  Json::Value oneJob(long jobId);
  void deleteJob(const std::vector<long>& jobIds);
  void changeStatus(long jobId, const std::string& status, const std::string& updateBy);
  // 立即执行一次（不抢分钟桶锁；禁止并发仍受运行锁约束）
  void once(long jobId, const std::string& lang);

  // ===== 调度日志 =====
  Json::Value jobLogList(const std::string& jobName, const std::string& jobGroup, const std::string& status,
                         const std::string& beginTime, const std::string& endTime, long skip, long take);
  void deleteJobLog(const std::vector<long>& jobLogIds);
  void cleanJobLog();

 private:
  // 分钟桶锁 PX90s / 禁止并发运行锁 PX1h（对齐 NestJS WINDOW_LOCK_TTL_MS / RUN_LOCK_TTL_MS）
  static constexpr long kWindowLockTtlMs = 90000;
  static constexpr long kRunLockTtlMs = 3600000;
  // misfire 补偿最多回溯 7 天，防 lastTick 损坏导致海量空转（对齐 Go jobMaxBackfillMins）
  static constexpr long kMaxBackfillMins = 7 * 24 * 60;

  std::mutex handlersMu_;
  std::map<std::string, std::function<void()>> handlers_;

  JobService();

  bool hasHandler(const std::string& name);
  std::function<void()> getHandler(const std::string& name);

  // 本轮应执行的 minute buckets（对齐 dueMinuteBuckets）
  std::vector<long> dueMinuteBuckets(long jobId, const std::string& expr, long currentMinute,
                                     const std::string& misfirePolicy);
  // 执行任务 + 写调度日志；返回 false=因禁止并发被跳过（不写日志，once 据此报错）
  bool runJob(const Json::Value& job, const std::function<void()>& handler);
  // 校验 invoke_target 已注册（新增/编辑保存时）
  void analysisInvokeTarget(const std::string& invokeTarget, const std::string& lang);
};
