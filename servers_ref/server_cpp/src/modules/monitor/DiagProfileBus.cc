#include "modules/monitor/DiagProfileBus.h"

#include <drogon/drogon.h>

#include <algorithm>
#include <chrono>
#include <random>
#include <thread>

#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "modules/monitor/DiagnosticsService.h"
#include "modules/monitor/WorkerQueryService.h"
#include "worker/WorkerRegistry.h"

namespace {
// 支持真实 CPU 采样的语言（cpp 不在内，结构化降级；与 NestJS PROFILEABLE_LANGS 逐字一致）
const std::vector<std::string> kProfileableLangs = {"nestjs", "go", "rust"};

bool isProfileable(const std::string& lang) {
  for (const auto& l : kProfileableLangs)
    if (l == lang) return true;
  return false;
}

std::string genRequestId() {
  std::random_device rd;
  std::mt19937_64 rng(rd());
  std::uniform_int_distribution<int> dist(0, 15);
  static const char* hex = "0123456789abcdef";
  std::string s;
  for (int i = 0; i < 16; ++i) s.push_back(hex[dist(rng)]);
  return WorkerRegistry::instance().workerId() + "_" + s;
}

std::string jsonCompact(const Json::Value& v) {
  Json::FastWriter writer;
  std::string s = writer.write(v);
  if (!s.empty() && s.back() == '\n') s.pop_back();
  return s;
}
}  // namespace

void DiagProfileBus::start() {
  // Drogon RedisClient 订阅：newSubscriber + subscribe(channel, callback)
  auto subscriber = RedisUtil::client()->newSubscriber();
  subscriber->subscribe(RedisKeys::kDiagProfileCmdChannel,
                        [](const std::string& channel, const std::string& message) {
                          try {
                            DiagProfileBus::instance().handleCommand(message);
                          } catch (const std::exception& e) {
                            std::cerr << "[diag] 指令处理异常: " << e.what() << '\n';
                          }
                        });
  // subscriber 生命周期需常驻：泄漏到静态持有，进程级常驻（对齐订阅进程不退出语义）
  static std::shared_ptr<drogon::nosql::RedisSubscriber> keepAlive = subscriber;
  std::cout << "[diag] CPU 采样指令总线已订阅\n";
}

void DiagProfileBus::handleCommand(const std::string& payload) {
  Json::Value cmd;
  Json::Reader reader;
  if (!reader.parse(payload, cmd) || !cmd.isObject()) return;
  if (!cmd["targets"].isArray()) return;
  std::string self = WorkerRegistry::instance().workerId();
  bool hit = false;
  for (const auto& t : cmd["targets"])
    if (t.asString() == self) hit = true;
  if (!hit) return;

  int seconds = std::min(60, std::max(1, cmd["seconds"].isInt() ? cmd["seconds"].asInt() : 10));
  int top = std::min(200, std::max(1, cmd["top"].isInt() ? cmd["top"].asInt() : 30));
  // cpp 不支持采样：runCpuProfile 返回结构化「不支持」结果（保请求-应答闭环）
  Json::Value result = DiagnosticsService::runCpuProfile(seconds, top, cmd["raw"].asBool());
  std::string key = RedisKeys::diagProfileResult(cmd["requestId"].asString(), self);
  try {
    RedisUtil::setEx(key, jsonCompact(result), RedisKeys::kDiagProfileResultTtl);
  } catch (const std::exception& e) {
    std::cerr << "[diag] 采样结果写回失败: " << e.what() << '\n';
  }
}

Json::Value DiagProfileBus::listWorkers() { return WorkerQueryService().getWorkerList(); }

Json::Value DiagProfileBus::dispatch(const std::string& target, int seconds, int top, bool raw) {
  // 无 target：采本进程（cpp 结构化降级）
  if (target.empty()) return DiagnosticsService::runCpuProfile(seconds, top, raw);

  Json::Value workers = WorkerQueryService().getWorkerList();

  if (target == "all") {
    std::vector<std::string> profileableIds;
    for (const auto& w : workers)
      if (isProfileable(w["lang"].asString())) profileableIds.push_back(w["id"].asString());
    std::string requestId = genRequestId();
    if (!profileableIds.empty()) publishCommand(requestId, profileableIds, seconds, top, raw);
    Json::Value results(Json::arrayValue);
    for (const auto& w : workers) {
      if (isProfileable(w["lang"].asString())) {
        results.append(awaitResult(requestId, w["id"].asString(), seconds));
      } else {
        Json::Value o(Json::objectValue);
        o["workerId"] = w["id"];
        o["lang"] = w["lang"];
        o["error"] = w["lang"].asString() + " 暂不支持采样";
        results.append(o);
      }
    }
    Json::Value out(Json::objectValue);
    out["results"] = results;
    return out;
  }

  // 指定单个 worker
  const Json::Value* targetWorker = nullptr;
  for (const auto& w : workers)
    if (w["id"].asString() == target) targetWorker = &w;
  if (!targetWorker) {
    Json::Value o(Json::objectValue);
    o["workerId"] = target;
    o["error"] = "worker 不在线";
    return o;
  }
  if (!isProfileable((*targetWorker)["lang"].asString())) {
    Json::Value o(Json::objectValue);
    o["workerId"] = target;
    o["lang"] = (*targetWorker)["lang"];
    o["error"] = (*targetWorker)["lang"].asString() + " 暂不支持采样";
    return o;
  }
  std::string requestId = genRequestId();
  publishCommand(requestId, {target}, seconds, top, raw);
  return awaitResult(requestId, target, seconds);
}

void DiagProfileBus::publishCommand(const std::string& requestId, const std::vector<std::string>& targets,
                                    int seconds, int top, bool raw) {
  Json::Value cmd(Json::objectValue);
  cmd["requestId"] = requestId;
  Json::Value targetArr(Json::arrayValue);
  for (const auto& t : targets) targetArr.append(t);
  cmd["targets"] = targetArr;
  cmd["seconds"] = seconds;
  cmd["top"] = top;
  cmd["raw"] = raw;
  cmd["wid"] = WorkerRegistry::instance().workerId();
  RedisUtil::publish(RedisKeys::kDiagProfileCmdChannel, jsonCompact(cmd));
}

Json::Value DiagProfileBus::awaitResult(const std::string& requestId, const std::string& workerId, int seconds) {
  std::string key = RedisKeys::diagProfileResult(requestId, workerId);
  auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds) + std::chrono::seconds(10);
  while (std::chrono::steady_clock::now() < deadline) {
    auto json = RedisUtil::get(key);
    if (json) {
      RedisUtil::del(key);
      Json::Value out;
      Json::Reader reader;
      if (reader.parse(*json, out)) return out;
      Json::Value err(Json::objectValue);
      err["workerId"] = workerId;
      err["error"] = "采样结果解析失败";
      return err;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
  }
  Json::Value err(Json::objectValue);
  err["workerId"] = workerId;
  err["error"] = "worker 未响应（可能离线、繁忙或不支持采样）";
  return err;
}
