#include "modules_biz/proxy_pool/ProxyStressService.h"

#include <drogon/drogon.h>

#include <algorithm>
#include <chrono>
#include <future>
#include <iostream>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "common/I18nCatalog.h"
#include "common/RedisUtil.h"
#include "common/DbUtil.h"
#include "modules_biz/proxy_pool/ProxyRedisKeys.h"
#include "modules_biz/proxy_pool/ProxyPoolService.h"

namespace {
// 预设压测目标（逐字对齐 NestJS PRESET_TARGETS）
struct Preset {
  const char* id;
  const char* label;
  const char* url;
  const char* method;
};
const std::vector<Preset> kPresets = {
    {"google", "Google", "https://www.google.com", "HEAD"},
    {"cloudflare", "Cloudflare", "https://1.1.1.1/cdn-cgi/trace", "GET"},
    {"openai", "OpenAI API", "https://api.openai.com/v1/models", "GET"},
    {"anthropic", "Anthropic API", "https://api.anthropic.com/v1/messages", "GET"},
    {"gemini", "Gemini API", "https://generativelanguage.googleapis.com/$discovery/rest", "GET"},
    {"httpbin", "HTTPBin", "https://httpbin.org/get", "GET"},
};

const std::vector<std::string> kValidModes = {"count", "duration", "step", "bandwidth", "explore", "socks_diag"};

// 16 字节 hex 随机（taskId / ticket）
std::string randomHex16() {
  std::random_device rd;
  std::mt19937_64 rng(rd());
  std::uniform_int_distribution<int> dist(0, 15);
  static const char* hex = "0123456789abcdef";
  std::string s;
  for (int i = 0; i < 32; ++i) s.push_back(hex[dist(rng)]);
  return s;
}

std::string jsonCompact(const Json::Value& v) {
  Json::StreamWriterBuilder b;
  b["indentation"] = "";
  return Json::writeString(b, v);
}

// SSE 帧：data: <json>\n\n
std::string sseFrame(const Json::Value& v) { return "data: " + jsonCompact(v) + "\n\n"; }

// 终态判定（done/error/stopped）。free 函数，避免在异步回调中悬垂引用局部 lambda
bool isTerminalStatus(const std::string& s) { return s == "done" || s == "error" || s == "stopped"; }

// SSE 订阅注册表：每个 SSE 连接持有一个 RedisSubscriber，终态到达后由事件循环延后销毁
// （避免在订阅回调内销毁自身导致 use-after-free）。进程级静态，加锁保护。
std::mutex g_sseSubMu;
std::map<std::string, std::shared_ptr<drogon::nosql::RedisSubscriber>> g_sseSubs;

void registerSseSub(const std::string& key, std::shared_ptr<drogon::nosql::RedisSubscriber> sub) {
  std::lock_guard<std::mutex> lock(g_sseSubMu);
  g_sseSubs[key] = std::move(sub);
}

void eraseSseSub(const std::string& key) {
  std::lock_guard<std::mutex> lock(g_sseSubMu);
  g_sseSubs.erase(key);
}
}  // namespace

ProxyStressService& ProxyStressService::instance() {
  static ProxyStressService inst;
  return inst;
}

void ProxyStressService::start() {
  // stop 信号为每任务一个频道（stress:stop:{taskId}），在 startTask 时按需 subscribe（避免依赖 psubscribe）。
  // 此处无全局订阅，仅占位说明启动钩子（与其他 service start() 风格一致）。
  std::cout << "[stress] 压测服务就绪（stop 信号按任务订阅）\n";
}

Json::Value ProxyStressService::getPresetTargets() const {
  Json::Value arr(Json::arrayValue);
  for (const auto& p : kPresets) {
    Json::Value o(Json::objectValue);
    o["id"] = p.id;
    o["label"] = p.label;
    o["url"] = p.url;
    o["method"] = p.method;
    arr.append(o);
  }
  return arr;
}

Json::Value ProxyStressService::listTasks(const ProxyTenant& tenant) {
  Json::Value arr(Json::arrayValue);
  const int owner = tenant.insertId();
  const auto index = ProxyRedisKeys::stressTenantTasks(owner);
  const auto taskIds = RedisUtil::smembers(index);
  for (size_t base = 0; base < taskIds.size(); base += 500) {
    const size_t end = std::min(base + 500, taskIds.size());
    using Fields = std::vector<std::pair<std::string, std::string>>;
    std::vector<std::future<Fields>> replies;
    for (size_t i = base; i < end; ++i) {
      auto promise = std::make_shared<std::promise<Fields>>();
      replies.push_back(promise->get_future());
      RedisUtil::client()->execCommandAsync(
          [promise](const drogon::nosql::RedisResult& reply) {
            try {
              Fields fields;
              const auto values = reply.asArray();
              for (size_t j = 0; j + 1 < values.size(); j += 2)
                fields.emplace_back(values[j].asString(), values[j + 1].asString());
              promise->set_value(std::move(fields));
            } catch (...) { promise->set_exception(std::current_exception()); }
          },
          [promise](const drogon::nosql::RedisException& error) {
            promise->set_exception(std::make_exception_ptr(error));
          }, "HGETALL %s", ProxyRedisKeys::stressTask(taskIds[i]).c_str());
    }
    for (size_t i = base; i < end; ++i) {
      const auto& taskId = taskIds[i];
      auto fields = replies[i - base].get();
      std::string status, mode, createdAt, proxyId, tenantId = "0";
      for (const auto& kv : fields) {
        if (kv.first == "status") status = kv.second;
        else if (kv.first == "mode") mode = kv.second;
        else if (kv.first == "createdAt") createdAt = kv.second;
        else if (kv.first == "proxyId") proxyId = kv.second;
        else if (kv.first == "tenantId") tenantId = kv.second;
      }
      if (status != "running" || tenantId != std::to_string(owner)) {
        RedisUtil::srem(index, taskId);
        continue;
      }
      Json::Value o(Json::objectValue);
      o["taskId"] = taskId;
      o["status"] = status;
      o["createdAt"] = createdAt.empty() ? 0 : static_cast<Json::Int64>(std::stoll(createdAt));
      o["proxyId"] = proxyId.empty() ? 0 : static_cast<Json::Int64>(std::stoll(proxyId));
      o["mode"] = mode;
      arr.append(o);
    }
  }
  return arr;
}

Json::Value ProxyStressService::startTask(const Json::Value& body, const std::string& lang, const ProxyTenant& tenant) {
  long proxyId = body.isMember("proxyId") && body["proxyId"].isIntegral() ? body["proxyId"].asInt64() : 0;
  std::string mode = body.isMember("mode") && body["mode"].isString() ? body["mode"].asString() : "count";
  bool validMode = false;
  for (const auto& m : kValidModes)
    if (m == mode) validMode = true;
  if (!validMode) throw ApiException("无效的压测模式: " + mode, 400);
  ProxyPoolService(tenant).findById(proxyId);
  const int owner = tenant.insertId();

  // Redis 原子检查并发限制
  long activeCount = RedisUtil::incr(ProxyRedisKeys::kStressActiveCount);
  if (activeCount > ProxyRedisKeys::kStressMaxConcurrentTasks) {
    RedisUtil::decr(ProxyRedisKeys::kStressActiveCount);
    throw ApiException(
        "最多同时运行 " + std::to_string(ProxyRedisKeys::kStressMaxConcurrentTasks) + " 个压测任务", 500);
  }
  RedisUtil::expire(ProxyRedisKeys::kStressActiveCount, ProxyRedisKeys::kStressActiveCountTtlSec);

  std::string taskId = randomHex16();
  std::string ticket = randomHex16();

  // 建任务 Hash（任何 worker 可读）
  std::string key = ProxyRedisKeys::stressTask(taskId);
  RedisUtil::hset(key, "status", "running");
  RedisUtil::hset(key, "ticket", ticket);
  RedisUtil::hset(key, "createdAt", std::to_string(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch()).count()));
  RedisUtil::hset(key, "proxyId", std::to_string(proxyId));
  RedisUtil::hset(key, "mode", mode);
  RedisUtil::hset(key, "tenantId", std::to_string(owner));
  RedisUtil::expire(key, ProxyRedisKeys::kStressTaskTtlSec);
  const auto index = ProxyRedisKeys::stressTenantTasks(owner);
  RedisUtil::sadd(index, taskId);
  RedisUtil::expire(index, ProxyRedisKeys::kStressTaskTtlSec);

  {
    std::lock_guard<std::mutex> lock(mu_);
    LocalTask lt;
    lt.abort = std::make_shared<std::atomic<bool>>(false);
    // 订阅本任务的 stop 信号频道：收到即置 abort（运行该任务的 worker 才订阅，对齐 NestJS subscribeStopChannel）
    auto abortFlag = lt.abort;
    lt.stopSub = RedisUtil::client()->newSubscriber();
    lt.stopSub->subscribe(ProxyRedisKeys::stressStop(taskId),
                          [abortFlag](const std::string& /*ch*/, const std::string& /*msg*/) {
                            abortFlag->store(true);
                          });
    localTasks_[taskId] = std::move(lt);
  }

  // 起 worker 线程（不阻塞事件循环；execCommandSync 在本线程同步）
  std::thread([this, taskId, proxyId, mode, owner] { runTask(taskId, proxyId, mode, owner); }).detach();

  Json::Value out(Json::objectValue);
  out["taskId"] = taskId;
  out["ticket"] = ticket;
  return out;
}

// worker 线程：cpp 无代理转发引擎（Drogon HttpClient 无代理支持），产出诚实 error 终态。
// 完整走运行态契约：终态 Hash + progress 广播 + active_count DECR + 本地清理。
void ProxyStressService::runTask(const std::string& taskId, long proxyId, const std::string& mode, int tenantId) {
  std::string key = ProxyRedisKeys::stressTask(taskId);
  std::shared_ptr<std::atomic<bool>> abort;
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = localTasks_.find(taskId);
    if (it != localTasks_.end()) abort = it->second.abort;
  }

  std::string status = "error";
  std::string error;
  try {
    // 校验代理存在（与 NestJS runStressTest 起手一致）
    auto r = DbUtil::db()->execSqlSync("SELECT name FROM biz_proxy WHERE id = ?" + ProxyTenant(tenantId).andSql(), proxyId);
    if (r.empty()) {
      error = "代理 " + std::to_string(proxyId) + " 不存在";
    } else if (abort && abort->load()) {
      status = "stopped";
      error = "任务已停止";
    } else {
      // knownGap：无代理转发引擎，无法经代理发压
      error = "server_cpp 为参考后端，未实现代理转发压测引擎（Drogon HttpClient 无代理出站支持）";
    }
  } catch (const std::exception& e) {
    std::cerr << "[stress] runTask 异常: " << e.what() << '\n';
    error = e.what();
  }

  try {
    RedisUtil::hset(key, "status", status);
    RedisUtil::hset(key, "error", error);
    RedisUtil::expire(key, ProxyRedisKeys::kStressTaskTtlSec);
    RedisUtil::srem(ProxyRedisKeys::stressTenantTasks(tenantId), taskId);
    Json::Value snap(Json::objectValue);
    snap["type"] = status;
    Json::Value data(Json::objectValue);
    data["error"] = error;
    snap["data"] = data;
    RedisUtil::publish(ProxyRedisKeys::stressProgress(taskId), jsonCompact(snap));
    RedisUtil::decr(ProxyRedisKeys::kStressActiveCount);
  } catch (const std::exception& e) {
    std::cerr << "[stress] 终态写回失败: " << e.what() << '\n';
  }

  // 销毁本任务的 stop 订阅延后到事件循环（RedisSubscriber 生命周期归 Drogon loop 线程管理，
  // 不在 worker 线程析构，对齐 DiagProfileBus 的 loop-affinity 处理）
  drogon::app().getLoop()->queueInLoop([this, taskId] {
    std::lock_guard<std::mutex> lock(mu_);
    localTasks_.erase(taskId);
  });
}

void ProxyStressService::stopTask(const std::string& taskId, const ProxyTenant& tenant) {
  const auto key = ProxyRedisKeys::stressTask(taskId);
  if (!RedisUtil::exists(key) || RedisUtil::hget(key, "tenantId").value_or("0") != std::to_string(tenant.insertId()))
    tenant.notFound();
  {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = localTasks_.find(taskId);
    if (it != localTasks_.end()) {
      it->second.abort->store(true);
      return;  // 本 worker 直接 abort
    }
  }
  // 幂等：已不在跑视为成功；在跑则 PUBLISH stop 通知运行该任务的 worker
  auto status = RedisUtil::hget(ProxyRedisKeys::stressTask(taskId), "status");
  if (status && *status == "running") RedisUtil::publish(ProxyRedisKeys::stressStop(taskId), "stop");
}

drogon::HttpResponsePtr ProxyStressService::buildSseResponse(const std::string& taskId, const std::string& ticket) {
  auto fields = RedisUtil::hgetall(ProxyRedisKeys::stressTask(taskId));
  std::string status, savedTicket, result, error;
  for (const auto& kv : fields) {
    if (kv.first == "status") status = kv.second;
    else if (kv.first == "ticket") savedTicket = kv.second;
    else if (kv.first == "result") result = kv.second;
    else if (kv.first == "error") error = kv.second;
  }

  if (status.empty()) {
    Json::Value e(Json::objectValue);
    e["error"] = "任务不存在";
    auto resp = drogon::HttpResponse::newHttpJsonResponse(e);
    resp->setStatusCode(drogon::k404NotFound);
    return resp;
  }
  if (ticket.empty() || ticket != savedTicket) {
    Json::Value e(Json::objectValue);
    e["error"] = "ticket 无效";
    auto resp = drogon::HttpResponse::newHttpJsonResponse(e);
    resp->setStatusCode(drogon::k403Forbidden);
    return resp;
  }

  const std::vector<std::string> terminal = {"done", "error", "stopped"};

  std::string channel = ProxyRedisKeys::stressProgress(taskId);
  // async stream：disableKickoffTimeout=true（长连接）
  auto resp = drogon::HttpResponse::newAsyncStreamResponse(
      [taskId, status, result, error, channel](drogon::ResponseStreamPtr stream) {
        auto sharedStream = std::shared_ptr<drogon::ResponseStream>(std::move(stream));

        // connected 事件
        {
          Json::Value c(Json::objectValue);
          c["type"] = "connected";
          Json::Value d(Json::objectValue);
          d["taskId"] = taskId;
          d["status"] = status;
          c["data"] = d;
          sharedStream->send(sseFrame(c));
        }

        // 初读已是终态：补发终态帧后关闭（无需订阅）
        if (isTerminalStatus(status)) {
          Json::Value f(Json::objectValue);
          f["type"] = status;
          if (!result.empty()) {
            Json::Value parsed;
            Json::Reader reader;
            if (reader.parse(result, parsed)) f["data"] = parsed;
          } else if (!error.empty()) {
            Json::Value d(Json::objectValue);
            d["error"] = error;
            f["data"] = d;
          }
          sharedStream->send(sseFrame(f));
          sharedStream->close();
          return;
        }

        // 订阅 progress 频道（任何 worker 可 serve）。subscriber 由全局注册表持有，
        // 终态到达时把销毁延后到事件循环（queueInLoop），避免在订阅回调内销毁自身导致 use-after-free。
        std::string regKey = taskId + ":" + randomHex16();
        auto sub = RedisUtil::client()->newSubscriber();
        registerSseSub(regKey, sub);
        sub->subscribe(channel, [sharedStream, regKey](const std::string& /*ch*/, const std::string& message) {
          Json::Value snap;
          Json::Reader reader;
          if (!reader.parse(message, snap)) return;
          sharedStream->send(sseFrame(snap));
          std::string type = snap.isMember("type") && snap["type"].isString() ? snap["type"].asString() : "";
          if (isTerminalStatus(type)) {
            sharedStream->close();
            // 延后到事件循环销毁 subscriber（当前正处于其回调内）
            drogon::app().getLoop()->queueInLoop([regKey] { eraseSseSub(regKey); });
          }
        });
      },
      true);
  resp->setContentTypeString("text/event-stream");
  resp->addHeader("Cache-Control", "no-cache");
  resp->addHeader("X-Accel-Buffering", "no");
  return resp;
}
