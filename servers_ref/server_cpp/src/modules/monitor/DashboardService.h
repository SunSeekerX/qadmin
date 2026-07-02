// 仪表盘聚合服务 — 对齐 NestJS mon_dashboard.controller getAll + mon_dashboard.service / server_php DashboardService
// 单接口聚合 server/mysql/redis/clickhouse/process/cluster，逐子系统容错降级：
//   任一子系统异常返回 fallback + cerr 完整信息，不拖垮整个面板（对齐 NestJS safe()）
// 复用本端既有逻辑：server→ServerService、redis→CacheService::getRedisInfo、cluster→WorkerQueryService::getAllWorkerMetrics
// 仅 mysql 状态、process（本进程）、clickhouse（弱依赖降级）为本服务自有

#pragma once

#include <json/json.h>

class DashboardService {
 public:
  // GET /monitor/dashboard：全量聚合
  static Json::Value getAll();
};
