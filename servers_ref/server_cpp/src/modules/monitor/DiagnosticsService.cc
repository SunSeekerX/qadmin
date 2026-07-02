#include "modules/monitor/DiagnosticsService.h"

#include <drogon/drogon.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <random>
#include <sstream>
#include <thread>

#include "common/Env.h"
#include "common/I18nCatalog.h"
#include "common/RedisUtil.h"
#include "common/DbUtil.h"
#include "modules/monitor/ServerService.h"
#include "worker/WorkerRegistry.h"

using drogon::orm::Result;

namespace {
constexpr const char* kDiagKeyConfig = "mon_diag_api_key";

// 进程累计 CPU 秒（getrusage utime+stime）
double rusageCpuSeconds() {
  struct rusage ru {};
  if (getrusage(RUSAGE_SELF, &ru) != 0) return 0.0;
  double user = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6;
  double sys = ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6;
  return user + sys;
}

// 进程 RSS 字节（/proc/self/statm resident * pagesize）
long long rssBytes() {
  std::ifstream f("/proc/self/statm");
  if (!f) return 0;
  long long size = 0, resident = 0;
  f >> size >> resident;
  return resident * sysconf(_SC_PAGESIZE);
}

std::string nowIso8601Ms() {
  auto now = std::chrono::system_clock::now();
  auto t = std::chrono::system_clock::to_time_t(now);
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000;
  std::tm tm{};
  gmtime_r(&t, &tm);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tm);
  char out[40];
  std::snprintf(out, sizeof(out), "%s.%03lldZ", buf, static_cast<long long>(ms));
  return out;
}

double round1(double v) { return std::round(v * 10.0) / 10.0; }
}  // namespace

std::string DiagnosticsService::selfWorkerId() { return WorkerRegistry::instance().workerId(); }

Json::Value DiagnosticsService::runCpuProfile(int seconds, int top, bool includeRaw) {
  // cpp 不在 PROFILEABLE_LANGS（仅 nestjs/go/rust），结构化降级不实采
  Json::Value o(Json::objectValue);
  o["workerId"] = selfWorkerId();
  o["lang"] = "cpp";
  o["pid"] = static_cast<int>(getpid());
  o["error"] = "cpp 暂不支持采样";
  return o;
}

Json::Value DiagnosticsService::getRealtimeStats() {
  double cpu0 = rusageCpuSeconds();
  auto t0 = std::chrono::steady_clock::now();
  std::this_thread::sleep_for(std::chrono::seconds(1));
  double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  double cpu1 = rusageCpuSeconds();
  double cpuPercent = elapsed > 0 ? std::max(0.0, cpu1 - cpu0) / elapsed * 100.0 : 0.0;
  double loopLagMs = std::max(0.0, (elapsed - 1.0) * 1000.0);
  long long rss = rssBytes();

  Json::Value mem(Json::objectValue);
  mem["rss"] = static_cast<Json::Int64>(rss);
  mem["heapUsed"] = static_cast<Json::Int64>(rss);
  mem["heapTotal"] = static_cast<Json::Int64>(rss);
  mem["external"] = 0;

  Json::Value o(Json::objectValue);
  o["workerId"] = selfWorkerId();
  o["lang"] = "cpp";
  o["pid"] = static_cast<int>(getpid());
  o["uptimeSec"] = static_cast<Json::Int64>(ServerService::uptimeSeconds());
  o["cpuPercent"] = round1(cpuPercent);
  // 无事件循环，用 sleep overshoot(ms) 近似主线程忙碌（对齐 server_php eventLoopLagMs）
  o["eventLoopLagMs"] = round1(loopLagMs);
  o["memory"] = mem;
  return o;
}

Json::Value DiagnosticsService::getRedisSlowLog(int count) {
  Json::Value rows(Json::arrayValue);
  try {
    for (const auto& e : RedisUtil::slowLog(count)) {
      Json::Value o(Json::objectValue);
      try {
        o["id"] = static_cast<Json::Int64>(std::stoll(e[0]));
        o["timestamp"] = static_cast<Json::Int64>(std::stoll(e[1]));
        o["durationUs"] = static_cast<Json::Int64>(std::stoll(e[2]));
      } catch (...) {
        o["id"] = e[0];
        o["timestamp"] = e[1];
        o["durationUs"] = e[2];
      }
      o["command"] = e[3];
      rows.append(o);
    }
  } catch (const std::exception& e) {
    std::cerr << "[diagnostics] Redis SLOWLOG 获取失败: " << e.what() << '\n';
  }
  return rows;
}

Json::Value DiagnosticsService::getAiReport() {
  Json::Value realtime = getRealtimeStats();
  long long rss = rssBytes();
  Json::Value metrics(Json::objectValue);
  metrics["memoryRss"] = static_cast<Json::Int64>(rss);
  metrics["heapUsed"] = static_cast<Json::Int64>(rss);
  metrics["heapTotal"] = static_cast<Json::Int64>(rss);
  metrics["heapSys"] = static_cast<Json::Int64>(rss);
  metrics["numGoroutine"] = 0;
  metrics["numGC"] = 0;
  metrics["gcPauseTotal"] = 0;
  metrics["uptime"] = static_cast<Json::Int64>(ServerService::uptimeSeconds());

  Json::Value o(Json::objectValue);
  o["generatedAt"] = nowIso8601Ms();
  o["realtime"] = realtime;
  o["metrics"] = metrics;
  o["slowQueries"] = Json::Value(Json::arrayValue);  // cpp 无慢 SQL 收集器，置空保持结构对齐
  o["redisSlowLog"] = getRedisSlowLog(20);
  o["hint"] = "cpuPercent/eventLoopLagMs 异常时用 cpu-profile 采样（本端 cpp 不支持采样，可采其他后端）";
  return o;
}

std::string DiagnosticsService::getDiagKey() {
  Result r = DbUtil::db()->execSqlSync("SELECT config_value FROM sys_config WHERE config_key = ?", kDiagKeyConfig);
  if (r.empty() || r[0]["config_value"].isNull()) return "";
  return r[0]["config_value"].as<std::string>();
}

std::string DiagnosticsService::regenerateDiagKey() {
  std::random_device rd;
  std::mt19937_64 rng(rd());
  std::uniform_int_distribution<int> dist(0, 15);
  static const char* hex = "0123456789abcdef";
  std::string key = "diag_";
  for (int i = 0; i < 48; ++i) key.push_back(hex[dist(rng)]);

  std::string now = DbUtil::utcNow();
  auto db = DbUtil::db();
  Result existing = db->execSqlSync("SELECT config_id FROM sys_config WHERE config_key = ?", kDiagKeyConfig);
  if (!existing.empty()) {
    db->execSqlSync("UPDATE sys_config SET config_value = ?, update_time = ? WHERE config_key = ?", key, now,
                    kDiagKeyConfig);
  } else {
    db->execSqlSync(
        "INSERT INTO sys_config (config_name, config_key, config_value, config_type, remark, create_by, update_by, "
        "create_time, update_time) VALUES (?, ?, ?, 'N', ?, '', '', ?, ?)",
        std::string("AI 诊断接口访问 Key"), kDiagKeyConfig, key, std::string("持有者可免登录访问 /monitor/diag/*"),
        now, now);
  }
  std::cout << "[diagnostics] AI 诊断 Key 已" << (existing.empty() ? "生成" : "重置") << "\n";
  return key;
}

void DiagnosticsService::assertDiagKey(const std::string& key, const std::string& lang) {
  // 公开通道默认关闭(env)，未开启时对外不暴露端点存在(404)
  if (!Env::get().monDiagPublicEnabled) throw ApiException("Not Found", 404);
  std::string expected = getDiagKey();
  if (expected.empty() || key.empty() || key != expected) throw ApiException("诊断 Key 无效或未配置", 401);
}
