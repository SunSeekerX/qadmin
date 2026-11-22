// 代理压测服务 — 对齐 NestJS proxy_stress.service.ts（运行态 Redis + Pub/Sub + active_count + SSE 契约）
//
// 跨后端契约（逐字，共库部署）：
//   qadmin:proxy:stress:task:{taskId}      Hash{status,ticket,createdAt,proxyId,mode,result?,error?} TTL 10min
//   qadmin:proxy:stress:progress:{taskId}  Pub/Sub 进度快照广播（SSE 订阅）
//   qadmin:proxy:stress:stop:{taskId}      Pub/Sub 跨 worker 停止信号（运行任务的 worker 订阅）
//   qadmin:proxy:stress:active_count       String INCR/DECR 全局并发限制 MAX_CONCURRENT_TASKS=2
//
// SSE：任何 worker 可读 task 元数据并 serve SSE（订阅 progress 频道）；运行任务的 worker 订阅 stop 信号。
// 这两条是 cross-backend 的承载部分，完整实现。
//
// 知缺口（knownGap）：cpp 为参考后端不承载代理转发流量，且 Drogon HttpClient 无代理支持（无 SOCKS/HTTP 代理出站），
//   故「经代理向目标发压」的负载引擎未实现。startTask 仍完整走运行态契约（占 active_count → Hash → 线程 →
//   progress/terminal 广播 → DECR），worker 线程产出诚实的 error 终态（说明无转发引擎）。SSE/stop/listTasks
//   对其他后端发起的任务完全可用。

#pragma once

#include <drogon/HttpRequest.h>
#include <drogon/HttpResponse.h>
#include <drogon/nosql/RedisClient.h>
#include <json/json.h>

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include "modules_biz/proxy_pool/ProxyTenant.h"

class ProxyStressService {
 public:
  static ProxyStressService& instance();

  // 启动 stop 信号订阅（main.cc 事件循环就绪后调用）
  void start();

  // 预设压测目标
  Json::Value getPresetTargets() const;

  // 当前租户运行中任务列表
  Json::Value listTasks(const ProxyTenant& tenant);

  // 启动任务：校验 → 占 active_count → 建 Hash → 起线程 → 返回 {taskId, ticket}
  // 并发超限抛 ApiException(409 风格，body code=500 文案对齐 NestJS ConflictException)
  Json::Value startTask(const Json::Value& body, const std::string& lang, const ProxyTenant& tenant);

  // 停止任务：本 worker 直接 abort；否则 PUBLISH stop 信号（幂等）
  void stopTask(const std::string& taskId, const ProxyTenant& tenant);

  // 构建 SSE 响应（ticket 校验失败返回 JSON 错误响应；否则 async stream 订阅 progress 频道）
  drogon::HttpResponsePtr buildSseResponse(const std::string& taskId, const std::string& ticket);

 private:
  ProxyStressService() = default;

  // worker 线程主体：cpp 无转发引擎，产出诚实 error 终态
  void runTask(const std::string& taskId, long proxyId, const std::string& mode, int tenantId);

  // 本 worker 运行中的任务状态：abort 标志 + 该任务的 stop 信号订阅（订阅 stress:stop:{taskId}）
  struct LocalTask {
    std::shared_ptr<std::atomic<bool>> abort;
    std::shared_ptr<drogon::nosql::RedisSubscriber> stopSub;
  };

  std::mutex mu_;
  std::map<std::string, LocalTask> localTasks_;
};
