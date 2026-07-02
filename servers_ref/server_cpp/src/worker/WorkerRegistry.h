// Worker 集群注册（跨语言协同契约）— 对齐 C# WorkerRegistry / Go/Rust
// qadmin:workers Hash field=workerId value=JSON{lang,pid,hostname,startedAt,lastHeartbeat}
// workerId = "cpp_{hostname}_{pid}"，lang="cpp"
// 心跳 qadmin:worker:{id}:heartbeat = "1" PX30000，每 10s 续期（Drogon app loop timer）

#pragma once

#include <json/json.h>

#include <chrono>
#include <ctime>
#include <string>
#include <unistd.h>

#include "common/RedisKeys.h"
#include "common/RedisUtil.h"

#include <drogon/drogon.h>

class WorkerRegistry {
 public:
  static WorkerRegistry& instance() {
    static WorkerRegistry inst;
    return inst;
  }

  const std::string& workerId() const { return workerId_; }

  // 启动注册 + 注册 10s 心跳定时器（在 Drogon 事件循环就绪后调用）
  void start() {
    registerWorker();
    heartbeat();
    // 10s 续期心跳（30s TTL，对齐契约）
    drogon::app().getLoop()->runEvery(10.0, [this] { heartbeat(); });
  }

  // 关停时注销
  void deregister() {
    auto redis = RedisUtil::client();
    redis->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "HDEL %s %s",
                                RedisKeys::kWorkers.c_str(), workerId_.c_str());
    RedisUtil::del(RedisKeys::workerHeartbeat(workerId_));
  }

 private:
  std::string workerId_;
  std::string hostname_;
  int pid_;
  std::string startedAt_;

  WorkerRegistry() {
    char host[256] = {0};
    gethostname(host, sizeof(host) - 1);
    hostname_ = host;
    pid_ = static_cast<int>(getpid());
    workerId_ = "cpp_" + hostname_ + "_" + std::to_string(pid_);
    startedAt_ = iso8601Now();
  }

  std::string iso8601Now() {
    auto now = std::chrono::system_clock::now();
    auto t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tm);
    return std::string(buf) + ".000Z";
  }

  void registerWorker() {
    Json::Value info(Json::objectValue);
    info["lang"] = "cpp";
    info["pid"] = pid_;
    info["hostname"] = hostname_;
    info["startedAt"] = startedAt_;
    writeWorkerHash(info);
  }

  void heartbeat() {
    RedisUtil::setPx(RedisKeys::workerHeartbeat(workerId_), "1", RedisKeys::kWorkerHeartbeatMs);
    Json::Value info(Json::objectValue);
    info["lang"] = "cpp";
    info["pid"] = pid_;
    info["hostname"] = hostname_;
    info["startedAt"] = startedAt_;
    info["lastHeartbeat"] = iso8601Now();
    writeWorkerHash(info);
  }

  void writeWorkerHash(const Json::Value& info) {
    Json::FastWriter writer;
    std::string json = writer.write(info);
    if (!json.empty() && json.back() == '\n') json.pop_back();
    RedisUtil::hset(RedisKeys::kWorkers, workerId_, json);
  }
};
