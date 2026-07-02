#include "modules/monitor/DashboardService.h"

#include <drogon/drogon.h>
#include <unistd.h>

#include <fstream>
#include <functional>
#include <string>

#include "modules/monitor/CacheService.h"
#include "modules/monitor/ClickhouseService.h"
#include "common/DbUtil.h"
#include "modules/monitor/ServerService.h"
#include "modules/monitor/WorkerQueryService.h"

using drogon::orm::Result;

namespace {
// 子系统采集包装：异常返回 fallback + cerr 完整信息（对齐 NestJS safe）
Json::Value safeRun(const std::function<Json::Value()>& fn, Json::Value fallback, const std::string& label) {
  try {
    return fn();
  } catch (const std::exception& e) {
    std::cerr << "[dashboard] " << label << " 采集失败: " << e.what() << '\n';
    return fallback;
  }
}

// MySQL 状态（VERSION + SHOW STATUS/VARIABLES + information_schema 表数，对齐 NestJS getMysqlStatus）
Json::Value getMysqlStatus() {
  auto db = DbUtil::db();
  auto one = [&](const std::string& sql, const char* col) -> std::string {
    Result r = db->execSqlSync(sql);
    return r.empty() || r[0][col].isNull() ? "" : r[0][col].as<std::string>();
  };
  std::string version = one("SELECT VERSION() AS version", "version");
  auto statusVal = [&](const std::string& name) -> long long {
    Result r = db->execSqlSync("SHOW STATUS LIKE '" + name + "'");
    if (r.empty() || r[0]["Value"].isNull()) return 0;
    try {
      return std::stoll(r[0]["Value"].as<std::string>());
    } catch (...) {
      return 0;
    }
  };
  auto varVal = [&](const std::string& name) -> long long {
    Result r = db->execSqlSync("SHOW VARIABLES LIKE '" + name + "'");
    if (r.empty() || r[0]["Value"].isNull()) return 0;
    try {
      return std::stoll(r[0]["Value"].as<std::string>());
    } catch (...) {
      return 0;
    }
  };

  long long uptime = statusVal("Uptime");
  Result tc = db->execSqlSync(
      "SELECT COUNT(*) AS count FROM information_schema.tables WHERE table_schema = DATABASE()");
  long long tableCount = tc.empty() ? 0 : tc[0]["count"].as<long long>();

  long long days = uptime / 86400, hours = (uptime % 86400) / 3600, minutes = (uptime % 3600) / 60;
  Json::Value o(Json::objectValue);
  o["version"] = version.empty() ? "Unknown" : version;
  o["uptime"] = std::to_string(days) + "天" + std::to_string(hours) + "小时" + std::to_string(minutes) + "分钟";
  o["uptimeSeconds"] = static_cast<Json::Int64>(uptime);
  o["connections"] = static_cast<Json::Int64>(statusVal("Threads_connected"));
  o["maxConnections"] = static_cast<Json::Int64>(varVal("max_connections"));
  o["threadsRunning"] = static_cast<Json::Int64>(statusVal("Threads_running"));
  o["queries"] = static_cast<Json::Int64>(statusVal("Questions"));
  o["slowQueries"] = static_cast<Json::Int64>(statusVal("Slow_queries"));
  o["tableCount"] = static_cast<Json::Int64>(tableCount);
  return o;
}

// 本进程信息（C++ 无 heap/gc 概念，rss 取 /proc/self/statm，对齐 server_php 字段口径）
Json::Value getProcessInfo() {
  long long rss = 0;
  std::string statm = "";
  {
    std::ifstream f("/proc/self/statm");
    if (f) {
      long long size = 0, resident = 0;
      f >> size >> resident;
      rss = resident * sysconf(_SC_PAGESIZE);
    }
  }
  Json::Value o(Json::objectValue);
  o["memoryRss"] = static_cast<Json::Int64>(rss);
  o["heapUsed"] = static_cast<Json::Int64>(rss);
  o["heapTotal"] = static_cast<Json::Int64>(rss);
  o["heapSys"] = static_cast<Json::Int64>(rss);
  o["numGoroutine"] = 0;
  o["numGC"] = 0;
  o["gcPauseTotal"] = 0;
  o["uptime"] = static_cast<Json::Int64>(ServerService::uptimeSeconds());
  return o;
}

Json::Value clickhouseFallback() {
  Json::Value o(Json::objectValue);
  o["connected"] = false;
  o["version"] = "";
  o["database"] = "";
  o["uptime"] = "";
  o["tableCount"] = 0;
  o["totalRows"] = 0;
  o["totalBytes"] = 0;
  o["topTables"] = Json::Value(Json::arrayValue);
  return o;
}
}  // namespace

Json::Value DashboardService::getAll() {
  // server 段五分项各自降级（对齐 NestJS：单分项异常不影响其余）
  Json::Value server(Json::objectValue);
  server["cpu"] = safeRun([] { return ServerService::getCpu(); }, Json::Value(Json::objectValue), "cpu");
  server["mem"] = safeRun([] { return ServerService::getMem(); }, Json::Value(Json::objectValue), "mem");
  server["sys"] = safeRun([] { return ServerService::getSys(); }, Json::Value(Json::objectValue), "sys");
  server["sysFiles"] = safeRun([] { return ServerService::getSysFiles(); }, Json::Value(Json::arrayValue), "sysFiles");
  server["node"] = safeRun([] { return ServerService::getNode(); }, Json::Value(Json::objectValue), "node");

  Json::Value redisFallback(Json::objectValue);
  redisFallback["info"] = Json::Value(Json::objectValue);
  redisFallback["commandStats"] = Json::Value(Json::arrayValue);
  redisFallback["dbSize"] = 0;

  Json::Value clusterFallback(Json::objectValue);
  clusterFallback["workers"] = Json::Value(Json::arrayValue);
  clusterFallback["metrics"] = Json::Value(Json::objectValue);
  clusterFallback["slots"] = Json::Value(Json::objectValue);

  Json::Value root(Json::objectValue);
  root["server"] = server;
  root["mysql"] = safeRun([] { return getMysqlStatus(); }, Json::Value(Json::objectValue), "mysql");
  root["redis"] = safeRun([] { return CacheService::getRedisInfo(); }, redisFallback, "redis");
  root["clickhouse"] = safeRun([] { return ClickhouseService::getOverview(); }, clickhouseFallback(), "clickhouse");
  root["process"] = safeRun([] { return getProcessInfo(); }, Json::Value(Json::objectValue), "process");
  root["cluster"] = safeRun([] { return WorkerQueryService().getAllWorkerMetrics(); }, clusterFallback, "cluster");
  return root;
}
