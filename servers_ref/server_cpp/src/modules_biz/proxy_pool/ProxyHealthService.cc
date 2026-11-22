#include "modules_biz/proxy_pool/ProxyHealthService.h"

#include <drogon/drogon.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <future>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include "common/Env.h"
#include "common/I18nCatalog.h"
#include "common/RedisUtil.h"
#include "common/TimeUtil.h"
#include "common/DbUtil.h"
#include "modules_biz/proxy_pool/ProxyPoolService.h"
#include "modules_biz/proxy_pool/ProxyRedisKeys.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
constexpr int kProbeTimeoutMs = 10000;
constexpr int kHealthFailThreshold = 3;  // 连续失败阈值（对齐 NestJS healthCheckFailures>=3）

// 进程内分片 ID（锁 token 跨实例唯一）
std::string shardId() {
  static std::string id = []() {
    char host[256] = {0};
#if !defined(_WIN32)
    gethostname(host, sizeof(host) - 1);
#endif
    return std::string(host) + "_0_" + std::to_string(getpid());
  }();
  return id;
}

// 从代理 url 解析 host/port（http://host:port、socks5://user:pass@host:port）
bool parseHostPort(const std::string& url, std::string& host, int& port) {
  auto schemeEnd = url.find("://");
  if (schemeEnd == std::string::npos) return false;
  std::string scheme = url.substr(0, schemeEnd);
  std::string rest = url.substr(schemeEnd + 3);
  size_t pathStart = rest.find_first_of("/?#");
  std::string authority = pathStart == std::string::npos ? rest : rest.substr(0, pathStart);
  auto at = authority.rfind('@');
  if (at != std::string::npos) authority = authority.substr(at + 1);
  auto colon = authority.rfind(':');
  if (colon == std::string::npos) {
    host = authority;
    port = (scheme == "socks5" || scheme == "socks5h" || scheme == "socks5+tls") ? 1080 : 80;
    return !host.empty();
  }
  host = authority.substr(0, colon);
  try {
    port = std::stoi(authority.substr(colon + 1));
  } catch (...) {
    return false;
  }
  return !host.empty() && port > 0;
}

// 脱敏代理 url（去凭据）
std::string maskUrl(const std::string& url) {
  auto schemeEnd = url.find("://");
  if (schemeEnd == std::string::npos) return url;
  std::string rest = url.substr(schemeEnd + 3);
  auto at = rest.find('@');
  if (at == std::string::npos) return url;
  return url.substr(0, schemeEnd + 3) + "***@" + rest.substr(at + 1);
}

// TCP connect 探测（带超时），成功返回 true
bool tcpProbe(const std::string& host, int port, int timeoutMs) {
  struct addrinfo hints {};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) return false;
  bool ok = false;
  for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
    int fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
    if (fd < 0) continue;
#if !defined(_WIN32)
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int rc = connect(fd, p->ai_addr, p->ai_addrlen);
    if (rc == 0) {
      ok = true;
    } else if (errno == EINPROGRESS) {
      fd_set wset;
      FD_ZERO(&wset);
      FD_SET(fd, &wset);
      struct timeval tv {};
      tv.tv_sec = timeoutMs / 1000;
      tv.tv_usec = (timeoutMs % 1000) * 1000;
      if (select(fd + 1, nullptr, &wset, nullptr, &tv) > 0) {
        int err = 0;
        socklen_t len = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len);
        ok = (err == 0);
      }
    }
    close(fd);
#else
    int rc = connect(fd, p->ai_addr, static_cast<int>(p->ai_addrlen));
    ok = (rc == 0);
    closesocket(fd);
#endif
    if (ok) break;
  }
  freeaddrinfo(res);
  return ok;
}
}  // namespace

bool ProxyHealthService::probeProxy(const std::string& url, long& latencyMs, std::string& err) {
  std::string host;
  int port = 0;
  auto start = std::chrono::steady_clock::now();
  if (!parseHostPort(url, host, port)) {
    latencyMs = 0;
    err = "无效代理 URL";
    return false;
  }
  bool ok = tcpProbe(host, port, kProbeTimeoutMs);
  latencyMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
  if (!ok) err = "代理不可达";
  return ok;
}

// 健康状态机（对齐 NestJS onHealthChanged）
void ProxyHealthService::onHealthChanged(long proxyId, bool healthy) {
  auto db = DbUtil::db();
  std::string now = DbUtil::utcNow();
  if (healthy) {
    // 读旧 is_healthy 判断是否需要广播
    Result r = db->execSqlSync("SELECT is_healthy FROM biz_proxy WHERE id = ?" + tenant_.andSql(), proxyId);
    if (r.empty()) return;
    bool wasHealthy = !r.empty() && r[0]["is_healthy"].as<int>() == 1;
    db->execSqlSync(
        "UPDATE biz_proxy SET is_healthy = 1, health_check_failures = 0, last_health_check = ?, update_time = ? "
        "WHERE id = ?" + tenant_.andSql(),
        now, now, proxyId);
    if (!wasHealthy) {
      ProxyPoolService(tenant_).syncProxyToRedis(proxyId);
      pool_->publishConfigChanged();
    }
    return;
  }
  // 不健康：failures+1
  db->execSqlSync(
      "UPDATE biz_proxy SET health_check_failures = health_check_failures + 1, last_health_check = ?, "
      "update_time = ? WHERE id = ?" + tenant_.andSql(),
      now, now, proxyId);
  Result r = db->execSqlSync("SELECT is_healthy, health_check_failures FROM biz_proxy WHERE id = ?" + tenant_.andSql(), proxyId);
  if (r.empty()) return;
  int failures = r[0]["health_check_failures"].as<int>();
  bool wasHealthy = r[0]["is_healthy"].as<int>() == 1;
  if (failures >= kHealthFailThreshold && wasHealthy) {
    db->execSqlSync("UPDATE biz_proxy SET is_healthy = 0, update_time = ? WHERE id = ?" + tenant_.andSql(), now, proxyId);
    ProxyPoolService(tenant_).syncProxyToRedis(proxyId);
    pool_->publishConfigChanged();
  }
}

void ProxyHealthService::recordHealthCheck(long proxyId, bool healthy, long latencyMs, const std::string& err,
                                           const std::string& url) {
  Json::Value entry(Json::objectValue);
  entry["time"] = TimeUtil::fmtUtc(std::time(nullptr));
  entry["healthy"] = healthy;
  entry["latencyMs"] = static_cast<Json::Int64>(latencyMs);
  if (!err.empty()) entry["error"] = err;
  Json::Value reqCtx(Json::objectValue);
  reqCtx["url"] = "tcp-connect";
  reqCtx["method"] = "CONNECT";
  reqCtx["proxy"] = maskUrl(url);
  entry["request"] = reqCtx;
  Json::StreamWriterBuilder b;
  b["indentation"] = "";
  std::string json = Json::writeString(b, entry);

  std::string key = ProxyRedisKeys::healthHistory(proxyId);
  RedisUtil::lpush(key, json);
  RedisUtil::ltrim(key, 0, ProxyRedisKeys::kHealthHistoryMax - 1);
  RedisUtil::expire(key, ProxyRedisKeys::kHealthHistoryTtl);
}

Json::Value ProxyHealthService::checkProxyById(long proxyId) {
  Result r = DbUtil::db()->execSqlSync("SELECT url FROM biz_proxy WHERE id = ?" + tenant_.andSql(), proxyId);
  if (r.empty()) tenant_.notFound();
  std::string url = r[0]["url"].as<std::string>();
  long latencyMs = 0;
  std::string err;
  bool healthy = probeProxy(url, latencyMs, err);
  onHealthChanged(proxyId, healthy);
  recordHealthCheck(proxyId, healthy, latencyMs, err, url);
  Json::Value out(Json::objectValue);
  out["healthy"] = healthy;
  out["latencyMs"] = static_cast<Json::Int64>(latencyMs);
  if (!err.empty()) out["error"] = err;
  return out;
}

// 代理质量检测（结果 shape 对齐 NestJS checkProxyQuality + 前端 proxies_tab.vue 渲染合同）——诚实降级：
// NestJS 经代理隧道发 HTTP 到 openai/anthropic/gemini/codex 测可达性 + 取出口 IP 算分 A-F。
// cpp 的 Drogon HttpClient 不支持上游代理隧道（见本文件健康检查 probeProxy 已退化为 TCP 探测），
// 无法经隧道发 HTTP，因此不做质量检测、不伪造分数（TCP 连通 != 质量好）。
// 前端只识别 target=base_connectivity/openai/anthropic/gemini/codex、status=pass/warn/fail、grade=A-F，
// 故对齐 server_c 既有形态：5 个已知 target 全 status=fail + grade=F，诚实说明写在各项 message（不伪造通过）。
Json::Value ProxyHealthService::checkProxyQuality(long proxyId) {
  Result r = DbUtil::db()->execSqlSync("SELECT url, name FROM biz_proxy WHERE id = ?" + tenant_.andSql(), proxyId);
  if (r.empty()) tenant_.notFound();

  long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();

  const char* kMsg = "server_cpp 暂不支持质量检测（Drogon HttpClient 不支持上游代理隧道）";
  const char* targets[] = {"base_connectivity", "openai", "anthropic", "gemini", "codex"};
  Json::Value items(Json::arrayValue);
  for (const char* t : targets) {
    Json::Value item(Json::objectValue);
    item["target"] = t;
    item["status"] = "fail";
    item["httpStatus"] = 0;
    item["latencyMs"] = 0;
    item["message"] = kMsg;
    items.append(item);
  }

  Json::Value out(Json::objectValue);
  out["proxyId"] = static_cast<Json::Int64>(proxyId);
  out["score"] = 0;
  out["grade"] = "F";
  out["summary"] = "通过 0 项，告警 0 项，失败 5 项";
  out["exitIp"] = "";
  out["exitRegion"] = "";
  out["baseLatencyMs"] = 0;
  out["checkedAt"] = static_cast<Json::Int64>(nowMs);
  out["items"] = items;
  return out;
}

void ProxyHealthService::checkAllProxies(bool cronOnly) {
  auto db = DbUtil::db();
  Result proxies = db->execSqlSync("SELECT id, tenant_id, url FROM biz_proxy WHERE status = 1" + tenant_.andSql());
  std::set<int> disabled;
  if (cronOnly) {
    auto configs = db->execSqlSync(std::string("SELECT tenant_id, config_json FROM biz_proxy_config WHERE config_key = 'health_check'") +
                                   (Env::get().tenantEnable ? "" : " AND tenant_id = 0"));
    for (const auto& row : configs) {
      if (row["config_json"].isNull()) continue;
      Json::Value config;
      Json::Reader reader;
      if (reader.parse(row["config_json"].as<std::string>(), config) && config["cronEnabled"].isBool() && !config["cronEnabled"].asBool())
        disabled.insert(row["tenant_id"].as<int>());
    }
  }
  // 并发探测（对齐 NestJS concurrency=10）：探测是阻塞 socket 调用，放线程池并行跑，
  // 避免 24 个代理串行叠加 10s 超时导致整体 >30s。探测纯本地无共享状态；探测结果收齐后
  // 再串行写 Redis/DB（onHealthChanged/recordHealthCheck 走共享 client，不在多线程里并发写）。
  struct ProbeItem {
    long id;
    int tenantId;
    std::string url;
    bool healthy = false;
    long latencyMs = 0;
    std::string err;
  };
  std::vector<ProbeItem> items;
  for (const auto& p : proxies) {
    int owner = Env::get().tenantEnable ? p["tenant_id"].as<int>() : 0;
    if (disabled.count(owner)) continue;
    items.push_back({p["id"].as<long>(), owner, p["url"].as<std::string>(), false, 0, ""});
  }

  constexpr size_t kConcurrency = 10;
  for (size_t base = 0; base < items.size(); base += kConcurrency) {
    size_t end = std::min(base + kConcurrency, items.size());
    std::vector<std::future<void>> futures;
    for (size_t i = base; i < end; ++i) {
      ProbeItem* it = &items[i];
      futures.push_back(std::async(std::launch::async, [this, it] { it->healthy = probeProxy(it->url, it->latencyMs, it->err); }));
    }
    for (auto& f : futures) f.get();
  }

  int healthyCnt = 0;
  for (const auto& it : items) {
    ProxyHealthService owned(pool_, ProxyTenant(it.tenantId, tenant_.lang));
    owned.onHealthChanged(it.id, it.healthy);
    try {
      owned.recordHealthCheck(it.id, it.healthy, it.latencyMs, it.err, it.url);
    } catch (const std::exception& e) {
      std::cerr << "[proxyHealth] 记录历史失败: " << e.what() << '\n';
    }
    if (it.healthy) healthyCnt++;
  }
  std::cout << "[proxyHealth] 健康检查完成: 健康 " << healthyCnt << ", 不健康 " << (items.size() - healthyCnt)
            << '\n';
}

bool ProxyHealthService::tryManualCheckAll() {
  std::string token = shardId() + ":manual:" + std::to_string(std::time(nullptr));
  // leader 锁：SET NX PX（TTL 动态估算，简化为固定 60s）
  if (!RedisUtil::setNxPx(ProxyRedisKeys::kHealthCheckLock, token, 60000)) return false;
  try {
    checkAllProxies();
  } catch (const std::exception& e) {
    std::cerr << "[proxyHealth] 全量检查异常: " << e.what() << '\n';
  }
  RedisUtil::delIfEq(ProxyRedisKeys::kHealthCheckLock, token);  // compare-and-del
  return true;
}

void ProxyHealthService::cronCheckAllProxies() {
  std::string token = shardId() + ":" + std::to_string(std::time(nullptr));
  if (!RedisUtil::setNxPx(ProxyRedisKeys::kHealthCheckLock, token, 60000)) return;
  try {
    checkAllProxies(true);
  } catch (const std::exception& e) {
    std::cerr << "[proxyHealth] cron 全量检查异常: " << e.what() << '\n';
  }
  RedisUtil::delIfEq(ProxyRedisKeys::kHealthCheckLock, token);
}

Json::Value ProxyHealthService::checkProxyUrls(const std::vector<std::string>& urls) {
  Json::Value results(Json::arrayValue);
  for (const auto& url : urls) {
    long latencyMs = 0;
    std::string err;
    bool healthy = probeProxy(url, latencyMs, err);
    Json::Value o(Json::objectValue);
    o["url"] = url;
    o["healthy"] = healthy;
    o["latencyMs"] = static_cast<Json::Int64>(latencyMs);
    if (!err.empty()) o["error"] = err;
    results.append(o);
  }
  return results;
}

Json::Value ProxyHealthService::getHealthHistory(long proxyId) {
  ProxyPoolService(tenant_).findById(proxyId);
  auto list = RedisUtil::lrange(ProxyRedisKeys::healthHistory(proxyId), 0, -1);
  Json::Value out(Json::arrayValue);
  Json::Reader reader;
  for (const auto& item : list) {
    Json::Value v;
    if (reader.parse(item, v) && v.isObject() && v.isMember("time")) out.append(v);
  }
  return out;
}

void ProxyHealthService::clearHealthHistory(long proxyId) {
  ProxyPoolService(tenant_).findById(proxyId);
  RedisUtil::del(ProxyRedisKeys::healthHistory(proxyId));
}
