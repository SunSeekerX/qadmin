#include "modules/monitor/TrendSamplerService.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <unistd.h>

#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "worker/WorkerRegistry.h"

namespace {
// 进程 RSS 字节（/proc/self/statm resident * pagesize），对齐 DiagnosticsService::rssBytes
long long rssBytes() {
  std::ifstream f("/proc/self/statm");
  long long size = 0, resident = 0;
  if (f >> size >> resident) return resident * static_cast<long long>(sysconf(_SC_PAGESIZE));
  return 0;
}
long long nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
      .count();
}
}  // namespace

void TrendSamplerService::sample() {
  // eventLoopLag 近似：测一次 ~10ms sleep 的超调（cpp 无事件循环，对齐 server_php/Diagnostics 口径）
  auto t0 = std::chrono::steady_clock::now();
  usleep(10000);
  double lagMs = std::max(
      0.0, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() - 10.0);
  long long now = nowMs();
  long long rss = rssBytes();

  std::lock_guard<std::mutex> lk(mtx_);

  Json::Value el(Json::objectValue);
  el["timestamp"] = static_cast<Json::Int64>(now);
  el["mean"] = lagMs;
  el["p50"] = lagMs;
  el["p99"] = lagMs;
  el["max"] = lagMs;
  eventLoopHistory_.append(el);

  Json::Value mem(Json::objectValue);
  mem["timestamp"] = static_cast<Json::Int64>(now);
  mem["rss"] = static_cast<Json::Int64>(rss);
  mem["heapUsed"] = static_cast<Json::Int64>(rss);  // cpp 无 heap 概念，别名 rss（对齐 dashboard 口径）
  mem["heapTotal"] = static_cast<Json::Int64>(rss);
  memoryHistory_.append(mem);

  // cpp 无连接池内省接口，总/空闲/排队报 0（诚实占位，字段 shape 与 NestJS 一致）
  Json::Value pool(Json::objectValue);
  pool["timestamp"] = static_cast<Json::Int64>(now);
  pool["total"] = 0;
  pool["free"] = 0;
  pool["queued"] = 0;
  mysqlPoolHistory_.append(pool);

  // 环形裁剪 ≤180 点
  auto trim = [](Json::Value& arr) {
    Json::Value removed;
    while (static_cast<int>(arr.size()) > kMaxSamples) arr.removeIndex(0, &removed);
  };
  trim(eventLoopHistory_);
  trim(memoryHistory_);
  trim(mysqlPoolHistory_);

  // 每 3 次（30s）写一次 Redis 快照供他端聚合
  if (++sampleCount_ % kSnapshotEvery == 0) {
    Json::Value trends = buildTrendsLocked();
    Json::StreamWriterBuilder wb;
    wb["indentation"] = "";
    RedisUtil::setEx(RedisKeys::workerSnapshot(WorkerRegistry::instance().workerId(), "trends"),
                     Json::writeString(wb, trends), RedisKeys::kWorkerSnapshotTtl);
  }
}

Json::Value TrendSamplerService::buildTrendsLocked() {
  Json::Value o(Json::objectValue);
  o["eventLoop"] = eventLoopHistory_;
  o["memory"] = memoryHistory_;
  o["mysqlPool"] = mysqlPoolHistory_;
  return o;
}

Json::Value TrendSamplerService::getTrends() {
  std::lock_guard<std::mutex> lk(mtx_);
  return buildTrendsLocked();
}

Json::Value TrendSamplerService::getAllWorkerTrends(const std::vector<std::string>& workerIds) {
  Json::Value out(Json::objectValue);
  for (const auto& wid : workerIds) {
    auto raw = RedisUtil::get(RedisKeys::workerSnapshot(wid, "trends"));
    if (!raw) continue;
    Json::Value parsed;
    Json::Reader reader;
    if (reader.parse(*raw, parsed) && parsed.isObject()) out[wid] = parsed;
    else std::cerr << "[trend] worker 趋势快照 JSON 损坏 " << wid << '\n';
  }
  return out;
}
