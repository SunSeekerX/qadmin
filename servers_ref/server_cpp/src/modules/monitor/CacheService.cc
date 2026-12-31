#include "modules/monitor/CacheService.h"

#include <drogon/drogon.h>

#include <algorithm>

#include "common/I18nCatalog.h"
#include "common/RedisKeys.h"
#include "common/RedisUtil.h"

namespace {
// 白名单分类：cacheName 为完整 key 前缀段（逐字对齐 NestJS cacheList）。故意排除运行态协同 key：
//   qadmin:workers / qadmin:worker:* / qadmin:lock:* / qadmin:admin:repeat:* —— 清了破坏系统，不作缓存监控类别
const std::vector<std::pair<std::string, std::string>>& cacheList() {
  static const std::vector<std::pair<std::string, std::string>> list = {
      {"qadmin:captcha", "验证码"},
      {"qadmin:admin:token", "用户Token"},
      {"qadmin:admin:tokens", "用户多会话Token"},
      {"qadmin:admin:version", "Token版本号"},
      {"qadmin:admin:name", "用户名缓存"},
      {"qadmin:admin:nick_name", "昵称缓存"},
      {"qadmin:admin:dept_id", "部门ID缓存"},
      {"qadmin:admin:dept_name", "部门名缓存"},
      {"qadmin:admin:permissions", "用户权限"},
      {"qadmin:admin:role_keys", "角色标识"},
      {"qadmin:admin:roles", "用户角色"},
      {"qadmin:admin:online", "在线用户"},
      {"qadmin:admin:login_attempts", "登录失败计数"},
      {"qadmin:sys:config", "系统配置缓存"},
      {"qadmin:sys:dict", "系统字典缓存"},
  };
  return list;
}

bool isCacheName(const std::string& cacheName) {
  for (const auto& item : cacheList())
    if (item.first == cacheName) return true;
  return false;
}

// cacheKey 必须落在某白名单前缀下（前缀 + ':'），防越权读/删运行态 key
bool isCacheKey(const std::string& cacheKey) {
  for (const auto& item : cacheList())
    if (cacheKey.rfind(item.first + ":", 0) == 0) return true;
  return false;
}

// INFO 文本 → 扁平 map（跳过 # 注释/空行，按首个冒号分隔）
std::vector<std::pair<std::string, std::string>> parseInfo(const std::string& info) {
  std::vector<std::pair<std::string, std::string>> out;
  size_t pos = 0;
  while (pos < info.size()) {
    size_t eol = info.find('\n', pos);
    std::string line = info.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
    pos = eol == std::string::npos ? info.size() : eol + 1;
    // 去尾部 \r
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    size_t b = line.find_first_not_of(' ');
    if (b == std::string::npos) continue;
    line = line.substr(b);
    if (line.empty() || line[0] == '#') continue;
    auto colon = line.find(':');
    if (colon == std::string::npos) continue;
    out.emplace_back(line.substr(0, colon), line.substr(colon + 1));
  }
  return out;
}

std::string infoField(const std::vector<std::pair<std::string, std::string>>& parsed, const std::string& key) {
  for (const auto& kv : parsed)
    if (kv.first == key) return kv.second;
  return "";
}
}  // namespace

Json::Value CacheService::getNames() {
  Json::Value rows(Json::arrayValue);
  for (const auto& item : cacheList()) {
    Json::Value o(Json::objectValue);
    o["cacheName"] = item.first;
    o["remark"] = item.second;
    rows.append(o);
  }
  return rows;
}

Json::Value CacheService::getRedisInfo() {
  auto parsed = parseInfo(RedisUtil::info());
  Json::Value root(Json::objectValue);
  root["dbSize"] = static_cast<Json::Int64>(RedisUtil::dbsize());
  Json::Value commandStats(Json::arrayValue);
  Json::Value hit(Json::objectValue);
  hit["name"] = "缓存命中成功";
  hit["value"] = infoField(parsed, "keyspace_hits");
  Json::Value miss(Json::objectValue);
  miss["name"] = "缓存命中失败";
  miss["value"] = infoField(parsed, "keyspace_misses");
  commandStats.append(hit);
  commandStats.append(miss);
  root["commandStats"] = commandStats;
  Json::Value infoObj(Json::objectValue);
  for (const auto& kv : parsed) infoObj[kv.first] = kv.second;
  root["info"] = infoObj;
  return root;
}

Json::Value CacheService::getKeys(const std::string& cacheName, const std::string& lang) {
  if (!isCacheName(cacheName)) throw I18n::bizError("FORBIDDEN", lang);
  Json::Value keys(Json::arrayValue);
  for (const auto& k : RedisUtil::scanKeys(cacheName + ":*")) keys.append(k);
  return keys;
}

Json::Value CacheService::getValue(const std::string& cacheName, const std::string& cacheKey, const std::string& lang) {
  if (!isCacheName(cacheName)) throw I18n::bizError("FORBIDDEN", lang);
  if (!isCacheKey(cacheKey)) throw I18n::bizError("FORBIDDEN", lang);
  if (cacheKey.rfind(cacheName + ":", 0) != 0) throw I18n::bizError("FORBIDDEN", lang);

  Json::Value cacheValue(Json::nullValue);
  std::string keyType = RedisUtil::type(cacheKey);
  if (keyType == "hash") {
    // hash 序列化为 JSON 字符串（对齐 NestJS JSON.stringify(hgetall)）
    Json::Value hashObj(Json::objectValue);
    for (const auto& fv : RedisUtil::hgetall(cacheKey)) hashObj[fv.first] = fv.second;
    Json::FastWriter writer;
    std::string s = writer.write(hashObj);
    if (!s.empty() && s.back() == '\n') s.pop_back();
    cacheValue = s;
  } else if (keyType == "set") {
    Json::Value arr(Json::arrayValue);
    for (const auto& m : RedisUtil::smembers(cacheKey)) arr.append(m);
    cacheValue = arr;
  } else if (keyType == "string") {
    auto v = RedisUtil::get(cacheKey);
    if (v) cacheValue = *v;
  }
  Json::Value o(Json::objectValue);
  o["cacheValue"] = cacheValue;
  o["cacheName"] = cacheName;
  o["cacheKey"] = cacheKey;
  return o;
}

void CacheService::clearCacheName(const std::string& cacheName, const std::string& lang) {
  if (!isCacheName(cacheName)) throw I18n::bizError("FORBIDDEN", lang);
  RedisUtil::scanDel(cacheName + ":*");
}

void CacheService::clearCacheKey(const std::string& cacheKey, const std::string& lang) {
  if (!isCacheKey(cacheKey)) throw I18n::bizError("FORBIDDEN", lang);
  RedisUtil::del(cacheKey);
}

void CacheService::clearCacheAll() {
  // 只清登录态/配置缓存前缀，不动 workers/lock 等运行态协同 key（对齐 NestJS clearCacheAll 仅清白名单类别）
  for (const auto& item : cacheList()) RedisUtil::scanDel(item.first + ":*");
  RedisUtil::scanDel(RedisKeys::kAdminSessionTokenPrefix + "*");
}
