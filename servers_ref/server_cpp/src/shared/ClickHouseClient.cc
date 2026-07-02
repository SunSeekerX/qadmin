#include "shared/ClickHouseClient.h"

#include <drogon/HttpClient.h>
#include <drogon/drogon.h>

#include <cctype>
#include <chrono>
#include <ctime>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>

#include "common/Env.h"
#include "common/I18nCatalog.h"

namespace {
// 探活缓存（进程内）：-1=未探活，1=可用，0=不可用；配合 lastProbeAt 控制 30s 重探
int g_available = -1;
std::time_t g_lastProbeAt = 0;
std::mutex g_probeMu;

constexpr double kReadTimeout = 8.0;   // 统计读 8s（CH 仅分析可丢，故障快速失败降级）
constexpr double kProbeTimeout = 5.0;  // 探活 5s
constexpr int kProbeRetry = 30;        // 探活失败后重探间隔（秒）

// URL 编码（param_ 拼装与 query 走 GET param）
std::string urlEncode(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : s) {
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
      out.push_back(static_cast<char>(c));
    else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 0xF]);
    }
  }
  return out;
}

// 拆 CLICKHOUSE_URL（http://host:port）→ origin（HttpClient 用）
std::string chOrigin() {
  std::string url = Env::get().clickhouseUrl;
  // url 形如 http://host:port[/...]，取 scheme://host:port
  auto schemeEnd = url.find("://");
  size_t hostStart = schemeEnd == std::string::npos ? 0 : schemeEnd + 3;
  auto pathStart = url.find('/', hostStart);
  std::string hostPort = pathStart == std::string::npos ? url.substr(hostStart) : url.substr(hostStart, pathStart - hostStart);
  std::string scheme = schemeEnd == std::string::npos ? "http" : url.substr(0, schemeEnd);
  return scheme + "://" + hostPort;
}

// 发起 CH HTTP POST（SQL 在 body，认证/库/参数走 query），返回 body；非 200 或网络失败抛 runtime_error
std::string httpPost(const std::string& sql, const std::map<std::string, std::string>& params, double timeout) {
  const Env& env = Env::get();
  auto client = drogon::HttpClient::newHttpClient(chOrigin());
  auto req = drogon::HttpRequest::newHttpRequest();
  req->setMethod(drogon::Post);
  std::string path = "/?database=" + urlEncode(env.clickhouseDatabase);
  for (const auto& kv : params) path += "&param_" + urlEncode(kv.first) + "=" + urlEncode(kv.second);
  req->setPath(path);
  req->addHeader("X-ClickHouse-User", env.clickhouseUser);
  if (!env.clickhousePassword.empty()) req->addHeader("X-ClickHouse-Key", env.clickhousePassword);
  req->setBody(sql);
  auto result = client->sendRequest(req, timeout);
  if (result.first != drogon::ReqResult::Ok || !result.second)
    throw std::runtime_error("ClickHouse 请求失败 result=" + std::to_string(static_cast<int>(result.first)));
  int status = result.second->getStatusCode();
  std::string body(result.second->getBody());
  if (status < 200 || status >= 300)
    throw std::runtime_error("ClickHouse HTTP " + std::to_string(status) + ": " + body.substr(0, 300));
  return body;
}

// 就绪探测：SELECT 1 成功置可用；失败记 lastProbeAt，30s 后才重探
void ensureAvailable() {
  std::lock_guard<std::mutex> lock(g_probeMu);
  if (g_available == 1) return;
  std::time_t now = std::time(nullptr);
  if (g_available == 0 && (now - g_lastProbeAt) < kProbeRetry) throw ApiException("ClickHouse 服务不可用", 503);
  g_lastProbeAt = now;
  try {
    httpPost("SELECT 1", {}, kProbeTimeout);
    g_available = 1;
  } catch (const std::exception& e) {
    g_available = 0;
    std::cerr << "[clickhouse] 探活失败: " << e.what() << '\n';
    throw ApiException("ClickHouse 服务不可用", 503);
  }
}
}  // namespace

namespace ClickHouseClient {

std::string database() { return Env::get().clickhouseDatabase; }

std::vector<Json::Value> query(const std::string& sql, const std::map<std::string, std::string>& params) {
  ensureAvailable();
  std::vector<Json::Value> rows;
  try {
    std::string body = httpPost(sql + " FORMAT JSONEachRow", params, kReadTimeout);
    std::istringstream iss(body);
    std::string line;
    Json::Reader reader;
    while (std::getline(iss, line)) {
      if (line.empty()) continue;
      Json::Value row;
      if (reader.parse(line, row)) rows.push_back(row);
    }
  } catch (const ApiException&) {
    throw;
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse] 查询失败: " << sql.substr(0, 200) << " | " << e.what() << '\n';
    throw ApiException("ClickHouse 服务不可用", 503);
  }
  return rows;
}

void command(const std::string& sql) {
  ensureAvailable();
  try {
    httpPost(sql, {}, kReadTimeout);
  } catch (const ApiException&) {
    throw;
  } catch (const std::exception& e) {
    std::cerr << "[clickhouse] 命令失败: " << sql.substr(0, 200) << " | " << e.what() << '\n';
    throw ApiException("ClickHouse 服务不可用", 503);
  }
}

}  // namespace ClickHouseClient
