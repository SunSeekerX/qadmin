// CPU 采样跨 worker 指令总线 — 对齐 NestJS mon_diag_profile_bus.service / server_php DiagProfileBus
// 两部分职责：
//   1) start()：常驻订阅 qadmin:diag:profile:cmd（Drogon RedisSubscriber），收到 targets 含本 worker 的指令时
//      本端「采样」（cpp 走结构化降级）写回 result key，形成请求-应答闭环
//   2) dispatch()：管理端 cpu-profile?worker= 来时，发布指令到 cmd channel，轮询 result key 取回目标进程结果
// PROFILEABLE_LANGS=['nestjs','go','rust']：cpp 不在内，dispatch 对 cpp 目标直接返回「暂不支持」不发指令；
//   订阅收到指向本端的指令也写回「不支持」结构（保协议完整，发起方不空等超时）

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

class DiagProfileBus {
 public:
  static DiagProfileBus& instance() {
    static DiagProfileBus inst;
    return inst;
  }

  // 启动订阅（Drogon 事件循环就绪后调用）
  void start();

  // 在线 worker 列表（供采样目标选择，复用 WorkerQueryService）
  Json::Value listWorkers();

  // 派发采样：无 target 采本进程；target=all 广播全部可采 worker；指定单个则总线点对点
  Json::Value dispatch(const std::string& target, int seconds, int top, bool raw);

 private:
  DiagProfileBus() = default;
  // 收到指令：targets 含本 worker 才采样写回 result key
  void handleCommand(const std::string& payload);
  // 轮询取回某 worker 的采样结果（取到即删；超时返回未响应）
  Json::Value awaitResult(const std::string& requestId, const std::string& workerId, int seconds);
  // 发布采样指令
  void publishCommand(const std::string& requestId, const std::vector<std::string>& targets, int seconds, int top,
                      bool raw);
};
