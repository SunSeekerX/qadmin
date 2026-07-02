// Worker 集群查询服务 — 只读聚合，对齐 NestJS mon_worker_registry.service.ts 查询部分 + Go monitor
// 自身注册/心跳已由 WorkerRegistry（login 切片）负责，这里只做跨语言 worker 聚合查询
// 心跳存在判定 + 惰性清理过期注册项；快照反序列化是系统边界，防损坏 JSON

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

class WorkerQueryService {
 public:
  // 在线 worker 列表（心跳存在判定 + 惰性清理）→ [{id,lang,pid,hostname,startedAt}]
  Json::Value getWorkerList();
  // 聚合所有在线 worker 的 process 快照 → {workers,metrics,slots}
  Json::Value getAllWorkerMetrics();
  // 在线 worker id 列表（趋势聚合用，对齐 NestJS getOnlineWorkers）
  std::vector<std::string> getOnlineWorkerIds();
};
