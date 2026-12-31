#include "modules/monitor/OnlineService.h"

#include <drogon/drogon.h>

#include <chrono>
#include <vector>

#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "modules/login/SessionCache.h"

namespace {
// JSON 反序列化是系统边界：防损坏/跨语言格式不一致
bool parseOnline(const std::string& raw, Json::Value& out) {
  Json::Reader reader;
  return reader.parse(raw, out) && out.isObject();
}

bool contains(const std::string& haystack, const std::string& needle) {
  if (needle.empty()) return true;
  return haystack.find(needle) != std::string::npos;
}

// 当前 UTC + expireSec 秒 → "yyyy-MM-ddTHH:mm:ss"（格式对齐同记录的 loginTime；用 gmtime 不用 localtime）
std::string expireTimeUtc(long expireSec) {
  auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()) + static_cast<std::time_t>(expireSec);
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[24];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tm);
  return buf;
}
}  // namespace

Json::Value OnlineService::online(const std::string& ipaddr, const std::string& userName) {
  Json::Value rows(Json::arrayValue);
  auto keys = RedisUtil::scanKeys(RedisKeys::kAdminOnlineAllPattern);
  for (const auto& key : keys) {
    auto raw = RedisUtil::get(key);
    if (!raw) continue;
    Json::Value data;
    if (!parseOnline(*raw, data)) continue;
    std::string un = data["userName"].asString();
    std::string ip = data["ipaddr"].asString();
    if (un.empty()) continue;  // 对齐 NestJS：无 userName 丢弃
    if (!contains(ip, ipaddr) || !contains(un, userName)) continue;
    // 响应投影：jwtToken/sessionId 不回吐（对齐 ResMonOnlineDto / Go ResOnlineUser）
    Json::Value o(Json::objectValue);
    o["tokenId"] = data["tokenId"];
    o["userName"] = data["userName"];
    o["browser"] = data["browser"];
    o["deptName"] = data["deptName"];
    o["ipaddr"] = data["ipaddr"];
    o["loginTime"] = data["loginTime"];
    o["os"] = data["os"];
    o["loginLocation"] = data["loginLocation"];
    // 在线记录与凭据同步滑动。
    // 负值两种：-1 无过期时间、-2 恰在 GET 与 TTL 之间过期；后者 GET 既已拿到值，按 0 表达"即将失效"
    long ttl = RedisUtil::ttl(key);
    long expireSec = ttl == -2 ? 0 : ttl;
    o["expireSec"] = static_cast<Json::Int64>(expireSec);
    o["expireTime"] = expireSec >= 0 ? expireTimeUtc(expireSec) : "";
    rows.append(o);
  }
  Json::Value result(Json::objectValue);
  result["rows"] = rows;
  result["total"] = static_cast<Json::Int64>(rows.size());
  return result;
}

void OnlineService::deletOnline(const std::string& tokenKey) {
  const auto prefix = RedisKeys::kAdminOnlinePrefix + ":";
  if (tokenKey.rfind(prefix, 0) != 0) return;
  const auto rest = tokenKey.substr(prefix.size());
  const auto pos = rest.find(':');
  const auto sid = pos == std::string::npos ? "" : rest.substr(pos + 1);
  long userId;
  try {
    userId = std::stol(rest.substr(0, pos));
  } catch (const std::exception& e) {
    std::cerr << "[online.deletOnline] 解析 userId 失败: " << e.what() << '\n';
    return;
  }
  auto raw = RedisUtil::get(tokenKey);
  if (!raw) {
    if (!sid.empty()) RedisUtil::del(RedisKeys::adminSessionToken(userId, sid));
    return;
  }
  Json::Value data;
  if (!parseOnline(*raw, data)) return;
  const auto token = data.get("jwtToken", "").asString();
  if (!token.empty()) SessionCache::revoke(userId, sid, token);
}
