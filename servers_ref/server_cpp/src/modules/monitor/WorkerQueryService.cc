#include "modules/monitor/WorkerQueryService.h"

#include <drogon/drogon.h>

#include <vector>

#include "common/RedisKeys.h"
#include "common/RedisUtil.h"

namespace {
// 在线 worker id 列表：HGETALL qadmin:workers → 心跳存在留下/不在则 HDEL 惰性清理（对齐 NestJS getOnlineWorkers）
std::vector<std::pair<std::string, std::string>> onlineWorkers() {
  std::vector<std::pair<std::string, std::string>> result;
  auto all = RedisUtil::hgetall(RedisKeys::kWorkers);
  for (const auto& [wid, json] : all) {
    if (RedisUtil::exists(RedisKeys::workerHeartbeat(wid)))
      result.emplace_back(wid, json);
    else
      RedisUtil::hdel(RedisKeys::kWorkers, wid);  // 惰性清理
  }
  return result;
}

// worker 注册项 JSON → 列表项；损坏返回 false
bool parseWorker(const std::string& id, const std::string& json, Json::Value& out) {
  Json::Value info;
  Json::Reader reader;
  if (!reader.parse(json, info) || !info.isObject()) {
    std::cerr << "worker 注册项 JSON 损坏 " << id << '\n';
    return false;
  }
  out = Json::Value(Json::objectValue);
  out["id"] = id;
  out["lang"] = info["lang"];
  out["pid"] = info["pid"];
  out["hostname"] = info["hostname"];
  out["startedAt"] = info["startedAt"];
  return true;
}
}  // namespace

Json::Value WorkerQueryService::getWorkerList() {
  Json::Value rows(Json::arrayValue);
  for (const auto& [wid, json] : onlineWorkers()) {
    Json::Value item;
    if (parseWorker(wid, json, item)) rows.append(item);
  }
  return rows;
}

std::vector<std::string> WorkerQueryService::getOnlineWorkerIds() {
  std::vector<std::string> ids;
  for (const auto& [wid, json] : onlineWorkers()) ids.push_back(wid);
  return ids;
}

Json::Value WorkerQueryService::getAllWorkerMetrics() {
  auto online = onlineWorkers();
  Json::Value workers(Json::arrayValue);
  Json::Value metrics(Json::objectValue);
  Json::Value slots(Json::objectValue);

  for (const auto& [wid, json] : online) {
    Json::Value item;
    if (!parseWorker(wid, json, item)) continue;
    // process 快照反序列化是系统边界，防损坏 JSON 拖垮整个聚合
    auto snapRaw = RedisUtil::get(RedisKeys::workerSnapshot(wid, "process"));
    Json::Value parsed(Json::nullValue);
    bool hasMetrics = false;
    if (snapRaw) {
      Json::Reader reader;
      if (reader.parse(*snapRaw, parsed))
        hasMetrics = !parsed.isNull();
      else
        std::cerr << "worker 快照 JSON 损坏 " << wid << '\n';
    }
    metrics[wid] = parsed;
    item["hasMetrics"] = hasMetrics;
    item["hasSlots"] = false;
    workers.append(item);
    Json::Value slot(Json::objectValue);
    slot["totalConcurrent"] = 0;
    slot["totalWaiting"] = 0;
    slots[wid] = slot;
  }

  Json::Value result(Json::objectValue);
  result["workers"] = workers;
  result["metrics"] = metrics;
  result["slots"] = slots;
  return result;
}
