// 资源趋势监控服务 — 对齐 NestJS mon_resource_monitor.service / server_php ResourceService
// 写端（固定 cron，分布式锁去重）：collectTableSizes（每 6h，写 sys_table_size_snapshot）
//   collectRedisMemory（每 1h，采样 redis 内存写 qadmin:sys:mem_snapshot List，最多 168 条）
// 读端：getLatestTableSizes（快照优先，无回退实时 information_schema）/ getTableSizeTrend / getLatestRedisMemory / getRedisMemoryHistory
// 单例（控制器读 + 固定 cron 线程写共用）

#pragma once

#include <json/json.h>

#include <string>

class ResourceMonitorService {
 public:
  static ResourceMonitorService& instance() {
    static ResourceMonitorService inst;
    return inst;
  }

  // ===== 写端（固定 cron 调用，已在外层抢分布式锁）=====
  void collectTableSizes();
  void collectRedisMemory();
  // 冷启动：List 为空时采集一条（不抢锁，对齐 server_php warmRedisMemorySnapshot）
  void warmRedisMemorySnapshot();

  // ===== 读端（控制器调用）=====
  Json::Value getLatestTableSizes();
  Json::Value getTableSizeTrend(const std::string& tableName, int days);
  Json::Value getLatestRedisMemory();
  Json::Value getRedisMemoryHistory(int limit);

 private:
  static constexpr int kSampleSize = 2000;  // 单次采样键数上限（对齐 NestJS sampleSize）
  static constexpr int kTopN = 50;          // topKeys / prefixStats 上限（对齐 NestJS topN）
  ResourceMonitorService() = default;
  // 采样一条 redis 内存快照并 LPUSH + LTRIM
  Json::Value sampleRedisMemorySnapshot();
};
