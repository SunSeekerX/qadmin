// Worker 资源趋势采样服务 — 行为对齐 NestJS mon_trend_sampler.service.ts
// 每 10s 采一个点（eventLoopLag/rss/mysqlPool 近似），内存环形 ≤180 点（30 分钟）
// 每 3 次（30s）写一次 Redis 快照 qadmin:worker:{id}:snapshot:trends（TTL 60s），供他端跨 worker 聚合
// 单例（采样线程写 + 控制器读共用，加锁保护历史向量）

#pragma once

#include <json/json.h>

#include <mutex>
#include <string>
#include <vector>

class TrendSamplerService {
 public:
  static TrendSamplerService& instance() {
    static TrendSamplerService inst;
    return inst;
  }

  // 采样一个点（采样线程每 10s 调；内部判定每 3 次写一次 Redis 快照）
  void sample();
  // 本端趋势 {eventLoop[],memory[],mysqlPool[]}（对齐 NestJS TrendsData）
  Json::Value getTrends();
  // 聚合远端 worker 趋势快照 → {workerId: TrendsData}（读 Redis snapshot:trends）
  Json::Value getAllWorkerTrends(const std::vector<std::string>& workerIds);

 private:
  static constexpr int kMaxSamples = 180;   // 30 分钟 x 每 10 秒
  static constexpr int kSnapshotEvery = 3;  // 每 3 次采样（30s）写一次快照
  TrendSamplerService() = default;

  std::mutex mtx_;
  Json::Value eventLoopHistory_{Json::arrayValue};
  Json::Value memoryHistory_{Json::arrayValue};
  Json::Value mysqlPoolHistory_{Json::arrayValue};
  long sampleCount_ = 0;

  Json::Value buildTrendsLocked();  // 调用方须持锁
};
