#include "modules_biz/proxy_pool/ProxyPoolService.h"

#include <drogon/drogon.h>

#include <algorithm>
#include <iostream>
#include <regex>
#include <set>
#include <string>

#include "common/RedisUtil.h"
#include "common/TimeUtil.h"
#include "common/DbUtil.h"
#include "common/I18nCatalog.h"
#include "modules_biz/proxy_pool/ProxyRedisKeys.h"
#include "modules_biz/proxy_pool/TlsFingerprintService.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}
long ji(const Json::Value& b, const char* k, long def = 0) {
  return b.isMember(k) && !b[k].isNull() ? b[k].asInt64() : def;
}
bool has(const Json::Value& b, const char* k) { return b.isMember(k) && !b[k].isNull(); }

// JSON value → 紧凑字符串（写 DB json 列 / Redis 用）
std::string toCompactJson(const Json::Value& v) {
  Json::StreamWriterBuilder b;
  b["indentation"] = "";
  return Json::writeString(b, v);
}

// 解析 DB json 列字符串（缺失/非法返回 null）
Json::Value parseJsonCol(const drogon::orm::Field& f) {
  if (f.isNull()) return Json::Value(Json::nullValue);
  Json::Value root;
  Json::Reader reader;
  std::string raw = f.as<std::string>();
  if (raw.empty() || !reader.parse(raw, root)) return Json::Value(Json::nullValue);
  return root;
}

// 代理行 → 完整 JSON（列表/详情用，字段 camelCase 对齐 NestJS 实体）
Json::Value proxyRowToJson(const Row& row) {
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["tenantId"] = row["tenant_id"].as<int>();
  o["name"] = row["name"].as<std::string>();
  o["url"] = row["url"].as<std::string>();
  o["status"] = row["status"].as<int>();
  o["isHealthy"] = row["is_healthy"].as<int>();
  o["lastHealthCheck"] = row["last_health_check"].isNull() ? Json::Value(Json::nullValue)
                                                           : Json::Value(row["last_health_check"].as<std::string>());
  o["healthCheckFailures"] = row["health_check_failures"].as<int>();
  o["totalRequests"] = row["total_requests"].as<Json::Int64>();
  o["successRequests"] = row["success_requests"].as<Json::Int64>();
  o["avgLatencyMs"] = row["avg_latency_ms"].as<int>();
  o["baseWeight"] = row["base_weight"].as<int>();
  o["tier"] = row["tier"].as<int>();
  o["softConcurrencyLimit"] = row["soft_concurrency_limit"].as<int>();
  o["hardConcurrencyLimit"] = row["hard_concurrency_limit"].as<int>();
  o["lastCapacityProbe"] = row["last_capacity_probe"].isNull()
                               ? Json::Value(Json::nullValue)
                               : Json::Value(row["last_capacity_probe"].as<std::string>());
  o["transportConfig"] = parseJsonCol(row["transport_config"]);
  o["expiresAt"] = row["expires_at"].isNull() ? Json::Value(Json::nullValue)
                                              : Json::Value(row["expires_at"].as<std::string>());
  o["fallbackMode"] = row["fallback_mode"].as<std::string>();
  o["backupProxyId"] =
      row["backup_proxy_id"].isNull() ? Json::Value(Json::nullValue) : Json::Value(row["backup_proxy_id"].as<long>());
  o["expiryWarnDays"] = row["expiry_warn_days"].as<int>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["updateTime"] = row["update_time"].isNull() ? "" : row["update_time"].as<std::string>();
  o["remark"] = row["remark"].as<std::string>();
  return o;
}

const char* kProxyCols =
    "id, tenant_id, name, url, status, is_healthy, last_health_check, health_check_failures, total_requests, success_requests, "
    "avg_latency_ms, base_weight, tier, soft_concurrency_limit, hard_concurrency_limit, last_capacity_probe, "
    "transport_config, expires_at, fallback_mode, backup_proxy_id, expiry_warn_days, create_time, update_time, remark";

Json::Value groupRowToJson(const Row& row) {
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["tenantId"] = row["tenant_id"].as<int>();
  o["name"] = row["name"].as<std::string>();
  o["description"] =
      row["description"].isNull() ? Json::Value(Json::nullValue) : Json::Value(row["description"].as<std::string>());
  o["status"] = row["status"].as<int>();
  o["sort"] = row["sort"].as<int>();
  o["transportConfig"] = parseJsonCol(row["transport_config"]);
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["updateTime"] = row["update_time"].isNull() ? "" : row["update_time"].as<std::string>();
  o["remark"] = row["remark"].as<std::string>();
  return o;
}
}  // namespace

// ========== Redis 路由契约 ==========

void ProxyPoolService::publishConfigChanged() {
  long version = RedisUtil::incr(ProxyRedisKeys::kRouteVersion);
  RedisUtil::publish(ProxyRedisKeys::kConfigChangedChannel, std::to_string(version));
}

// 实体行 → ProxyStaticConfig JSON（Redis configs Hash 值，逐字对齐跨后端字段名）
Json::Value ProxyPoolService::buildStaticConfig(long id) {
  Result r = DbUtil::db()->execSqlSync(std::string("SELECT ") + kProxyCols + " FROM biz_proxy WHERE id = ?" + tenant_.andSql(), id);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value cfg(Json::objectValue);
  cfg["id"] = row["id"].as<long>();
  cfg["tenantId"] = row["tenant_id"].as<int>();
  cfg["name"] = row["name"].as<std::string>();
  cfg["url"] = row["url"].as<std::string>();
  cfg["status"] = row["status"].as<int>();
  cfg["isHealthy"] = row["is_healthy"].as<int>() == 1;
  cfg["baseWeight"] = row["base_weight"].as<int>();
  cfg["tier"] = row["tier"].as<int>();
  // groupIds
  Json::Value groupIds(Json::arrayValue);
  Result rels = DbUtil::db()->execSqlSync("SELECT group_id FROM biz_proxy_group_rel WHERE proxy_id = ?" + tenant_.andSql(), id);
  for (const auto& rel : rels) groupIds.append(rel["group_id"].as<long>());
  cfg["groupIds"] = groupIds;
  cfg["softConcurrencyLimit"] = row["soft_concurrency_limit"].as<int>();
  cfg["hardConcurrencyLimit"] = row["hard_concurrency_limit"].as<int>();
  Json::Value tc = parseJsonCol(row["transport_config"]);
  if (!tc.isNull()) cfg["transportConfig"] = tc;
  if (!row["expires_at"].isNull()) {
    // expiresAtMs：UTC datetime 字符串 → epoch ms
    std::tm tm{};
    if (std::sscanf(row["expires_at"].as<std::string>().c_str(), "%d-%d-%d %d:%d:%d", &tm.tm_year, &tm.tm_mon,
                    &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec) >= 3) {
      tm.tm_year -= 1900;
      tm.tm_mon -= 1;
#if defined(_WIN32)
      std::time_t t = _mkgmtime(&tm);
#else
      std::time_t t = timegm(&tm);
#endif
      cfg["expiresAtMs"] = static_cast<Json::Int64>(static_cast<long long>(t) * 1000);
    }
  }
  cfg["fallbackMode"] = row["fallback_mode"].as<std::string>();
  if (!row["backup_proxy_id"].isNull()) cfg["backupProxyId"] = row["backup_proxy_id"].as<long>();
  cfg["expiryWarnDays"] = row["expiry_warn_days"].as<int>();
  return cfg;
}

void ProxyPoolService::syncProxyToRedis(long id) {
  Json::Value cfg = buildStaticConfig(id);
  if (cfg.isNull()) return;
  RedisUtil::hset(ProxyRedisKeys::kConfigs, std::to_string(id), toCompactJson(cfg));
}

// seed-if-absent：Redis configs 为空时从 MySQL 种子（HSETNX 不覆盖共享 key）
void ProxyPoolService::seedRedisIfAbsent() {
  if (RedisUtil::exists(ProxyRedisKeys::kConfigs)) return;
  auto db = DbUtil::db();
  Result proxies = db->execSqlSync("SELECT id FROM biz_proxy");
  for (const auto& p : proxies) {
    long id = p["id"].as<long>();
    Json::Value cfg = buildStaticConfig(id);
    if (!cfg.isNull()) RedisUtil::hsetnx(ProxyRedisKeys::kConfigs, std::to_string(id), toCompactJson(cfg));
  }
  Result groups = db->execSqlSync("SELECT id, tenant_id, name, status, transport_config FROM biz_proxy_group ORDER BY sort ASC, id ASC");
  for (const auto& g : groups) {
    Json::Value gc(Json::objectValue);
    gc["id"] = g["id"].as<long>();
    gc["tenantId"] = g["tenant_id"].as<int>();
    gc["name"] = g["name"].as<std::string>();
    gc["status"] = g["status"].as<int>();
    Json::Value tc = parseJsonCol(g["transport_config"]);
    if (!tc.isNull()) gc["transportConfig"] = tc;
    RedisUtil::hsetnx(ProxyRedisKeys::kGroups, std::to_string(g["id"].as<long>()), toCompactJson(gc));
  }
  Result rels = db->execSqlSync("SELECT proxy_id, group_id FROM biz_proxy_group_rel");
  for (const auto& rel : rels) {
    RedisUtil::sadd(ProxyRedisKeys::groupMembers(rel["group_id"].as<long>()),
                    std::to_string(rel["proxy_id"].as<long>()));
  }
  RedisUtil::setnx(ProxyRedisKeys::kRouteVersion, "1");
  std::cout << "[proxy] Redis 配置已 seed (seed-if-absent)\n";
}

// ========== sanitize ==========

std::string ProxyPoolService::sanitizeTransportConfigJson(const Json::Value& tc) {
  if (!tc.isObject()) return "";
  Json::Value cleaned(Json::objectValue);
  for (const auto& k : tc.getMemberNames())
    if (!tc[k].isNull()) cleaned[k] = tc[k];
  if (cleaned.getMemberNames().empty()) return "";
  return toCompactJson(cleaned);
}

// ========== 初始化数据 ==========

Json::Value ProxyPoolService::getInitData() {
  auto db = DbUtil::db();
  Result proxies = db->execSqlSync(std::string("SELECT ") + kProxyCols + " FROM biz_proxy WHERE 1=1" + tenant_.andSql() + " ORDER BY id DESC");
  Json::Value proxyRows(Json::arrayValue);
  for (const auto& row : proxies) proxyRows.append(proxyRowToJson(row));

  Result groups = db->execSqlSync(
      "SELECT id, tenant_id, name, description, status, sort, transport_config, create_time, update_time, remark "
      "FROM biz_proxy_group WHERE 1=1" + tenant_.andSql() + " ORDER BY sort ASC, id ASC");
  Json::Value groupRows(Json::arrayValue);
  for (const auto& row : groups) groupRows.append(groupRowToJson(row));

  Result rels = db->execSqlSync("SELECT proxy_id, group_id FROM biz_proxy_group_rel WHERE 1=1" + tenant_.andSql());
  Json::Value proxyGroups(Json::objectValue);
  for (const auto& rel : rels) {
    std::string pid = std::to_string(rel["proxy_id"].as<long>());
    if (!proxyGroups.isMember(pid)) proxyGroups[pid] = Json::Value(Json::arrayValue);
    proxyGroups[pid].append(rel["group_id"].as<long>());
  }

  Json::Value out(Json::objectValue);
  Json::Value proxiesObj(Json::objectValue);
  proxiesObj["rows"] = proxyRows;
  proxiesObj["total"] = static_cast<Json::Int64>(proxyRows.size());
  out["proxies"] = proxiesObj;
  Json::Value groupsObj(Json::objectValue);
  groupsObj["rows"] = groupRows;
  out["groups"] = groupsObj;
  out["proxyGroups"] = proxyGroups;
  out["healthCheckConfig"] = getHealthCheckConfig();
  out["transportConfig"] = getTransportConfig();
  return out;
}

// ========== 代理 CRUD ==========

Json::Value ProxyPoolService::list(const std::string& name, int status, bool hasStatus, int isHealthy, bool hasHealthy,
                                   int groupId, bool hasGroup, long pageNum, long pageSize) {
  std::string from = "FROM biz_proxy";
  std::string where = " WHERE 1=1" + tenant_.andSql("biz_proxy");
  if (hasGroup) {
    where += " AND id IN (SELECT proxy_id FROM biz_proxy_group_rel WHERE group_id = " + std::to_string(groupId)
        + tenant_.andSql() + ")";
  }
  if (!name.empty()) where += " AND name LIKE " + DbUtil::quote("%" + name + "%");
  if (hasStatus) where += " AND status = " + std::to_string(status);
  if (hasHealthy) where += " AND is_healthy = " + std::to_string(isHealthy);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total " + from + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql = std::string("SELECT ") + kProxyCols + " " + from + where + " ORDER BY id DESC";
  if (pageNum > 0 && pageSize > 0) sql += " LIMIT " + std::to_string((pageNum - 1) * pageSize) + ", " +
                                          std::to_string(pageSize);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(proxyRowToJson(row));
  Json::Value out(Json::objectValue);
  out["rows"] = rows;
  out["total"] = static_cast<Json::Int64>(total);
  return out;
}

Json::Value ProxyPoolService::findById(long id) {
  Result r = DbUtil::db()->execSqlSync(std::string("SELECT ") + kProxyCols + " FROM biz_proxy WHERE id = ?" + tenant_.andSql(), id);
  if (r.empty()) tenant_.notFound();
  return proxyRowToJson(r[0]);
}

Json::Value ProxyPoolService::create(const Json::Value& body, const std::string& userName) {
  validateReferences(body);
  std::string now = DbUtil::utcNow();
  std::string tc = has(body, "transportConfig") ? sanitizeTransportConfigJson(body["transportConfig"]) : "";
  // 到期时间为业务时区字符串 → UTC（空串=清除）
  std::string expiresAt;
  bool hasExpires = has(body, "expiresAt") && !js(body, "expiresAt").empty();
  if (hasExpires) TimeUtil::bizBeginToUtc(js(body, "expiresAt"), expiresAt);
  bool hasBackup = has(body, "backupProxyId");

  // 用 quote() 内联拼接（与本文件 update/setProxyGroups 风格一致），可空列按需写 NULL
  std::string sql =
      "INSERT INTO biz_proxy (tenant_id, name, url, base_weight, tier, transport_config, expires_at, fallback_mode, "
      "backup_proxy_id, expiry_warn_days, create_by, update_by, create_time, update_time) VALUES (" +
      std::to_string(tenant_.insertId()) + ", " + DbUtil::quote(js(body, "name")) + ", " + DbUtil::quote(js(body, "url")) + ", " +
      std::to_string(ji(body, "baseWeight", 30)) + ", " + std::to_string(ji(body, "tier", 3)) + ", " +
      (tc.empty() ? std::string("NULL") : DbUtil::quote(tc)) + ", " +
      (hasExpires ? DbUtil::quote(expiresAt) : std::string("NULL")) + ", " +
      DbUtil::quote(js(body, "fallbackMode", "none")) + ", " +
      (hasBackup ? std::to_string(ji(body, "backupProxyId")) : std::string("NULL")) + ", " +
      std::to_string(ji(body, "expiryWarnDays", 0)) + ", " + DbUtil::quote(userName) + ", " +
      DbUtil::quote(userName) + ", " + DbUtil::quote(now) + ", " + DbUtil::quote(now) + ")";
  Result r = DbUtil::db()->execSqlSync(sql);
  long id = r.insertId();
  syncProxyToRedis(id);
  publishConfigChanged();
  Json::Value out(Json::objectValue);
  out["id"] = id;
  out["message"] = "创建成功";
  return out;
}

Json::Value ProxyPoolService::createMany(const Json::Value& items, const std::string& userName) {
  Json::Value out(Json::objectValue);
  Json::Value createdIds(Json::arrayValue);
  Json::Value errors(Json::arrayValue);
  int created = 0;
  // URL 校验（socks4 已移除，对齐 NestJS urlPattern）
  static const std::regex urlPattern(R"(^(https?|socks5\+tls|socks5h|socks5)://([^:@]+:[^:@]+@)?[^:/?#]+:\d+$)",
                                     std::regex::icase);
  std::string now = DbUtil::utcNow();
  if (items.isArray()) {
    for (Json::ArrayIndex i = 0; i < items.size(); ++i) {
      const Json::Value& item = items[i];
      std::string url = js(item, "url");
      // trim
      auto b = url.find_first_not_of(" \t");
      auto e = url.find_last_not_of(" \t");
      url = (b == std::string::npos) ? "" : url.substr(b, e - b + 1);
      if (url.empty()) {
        Json::Value err(Json::objectValue);
        err["index"] = i;
        err["url"] = js(item, "url");
        err["reason"] = "URL 为空";
        errors.append(err);
        continue;
      }
      if (!std::regex_match(url, urlPattern)) {
        Json::Value err(Json::objectValue);
        err["index"] = i;
        err["url"] = url;
        err["reason"] = "URL 格式错误，需要 protocol://host:port";
        errors.append(err);
        continue;
      }
      Result r = DbUtil::db()->execSqlSync(
          "INSERT INTO biz_proxy (tenant_id, name, url, create_by, update_by, create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?)",
          tenant_.insertId(), js(item, "name"), url, userName, userName, now, now);
      long id = r.insertId();
      syncProxyToRedis(id);
      createdIds.append(id);
      created++;
    }
  }
  if (created > 0) publishConfigChanged();
  out["created"] = created;
  out["failed"] = static_cast<int>(errors.size());
  out["createdIds"] = createdIds;
  out["errors"] = errors;
  out["message"] = errors.size() ? ("已创建 " + std::to_string(created) + " 个，失败 " +
                                    std::to_string(errors.size()) + " 个")
                                  : ("已创建 " + std::to_string(created) + " 个代理");
  return out;
}

void ProxyPoolService::update(long id, const Json::Value& body, const std::string& userName) {
  findById(id);
  validateReferences(body);
  std::string sets;
  if (has(body, "name")) sets += "name = " + DbUtil::quote(js(body, "name")) + ", ";
  if (has(body, "url")) sets += "url = " + DbUtil::quote(js(body, "url")) + ", ";
  if (has(body, "status")) sets += "status = " + std::to_string(ji(body, "status")) + ", ";
  if (has(body, "baseWeight")) sets += "base_weight = " + std::to_string(ji(body, "baseWeight")) + ", ";
  if (has(body, "tier")) sets += "tier = " + std::to_string(ji(body, "tier")) + ", ";
  if (has(body, "transportConfig")) {
    std::string tc = sanitizeTransportConfigJson(body["transportConfig"]);
    sets += "transport_config = " + (tc.empty() ? std::string("NULL") : DbUtil::quote(tc)) + ", ";
  }
  // 到期字段（expiresAt 空串=清除 NULL；业务时区字符串→UTC）
  if (has(body, "expiresAt") || (body.isMember("expiresAt") && body["expiresAt"].isString())) {
    std::string raw = js(body, "expiresAt");
    if (raw.empty()) {
      sets += "expires_at = NULL, ";
    } else {
      std::string utc;
      if (TimeUtil::bizBeginToUtc(raw, utc)) sets += "expires_at = " + DbUtil::quote(utc) + ", ";
    }
  }
  if (has(body, "fallbackMode")) sets += "fallback_mode = " + DbUtil::quote(js(body, "fallbackMode")) + ", ";
  if (body.isMember("backupProxyId")) {
    sets += "backup_proxy_id = " +
            (body["backupProxyId"].isNull() ? std::string("NULL") : std::to_string(ji(body, "backupProxyId"))) + ", ";
  }
  if (has(body, "expiryWarnDays")) sets += "expiry_warn_days = " + std::to_string(ji(body, "expiryWarnDays")) + ", ";
  sets += "update_by = " + DbUtil::quote(userName) + ", update_time = " + DbUtil::quote(DbUtil::utcNow());
  DbUtil::db()->execSqlSync("UPDATE biz_proxy SET " + sets + " WHERE id = " + std::to_string(id) + tenant_.andSql());
  syncProxyToRedis(id);
  publishConfigChanged();
}

void ProxyPoolService::deleteOne(long id) {
  findById(id);
  auto db = DbUtil::db();
  db->execSqlSync("DELETE FROM biz_proxy_group_rel WHERE proxy_id = ?" + tenant_.andSql(), id);
  db->execSqlSync("DELETE FROM biz_proxy WHERE id = ?" + tenant_.andSql(), id);
  RedisUtil::hdel(ProxyRedisKeys::kConfigs, std::to_string(id));
  publishConfigChanged();
}

void ProxyPoolService::deleteMany(const std::vector<long>& ids) {
  if (ids.empty()) return;
  requireProxyIds(ids);
  std::string idList = DbUtil::joinIds(ids);
  auto db = DbUtil::db();
  db->execSqlSync("DELETE FROM biz_proxy_group_rel WHERE proxy_id IN (" + idList + ")" + tenant_.andSql());
  db->execSqlSync("DELETE FROM biz_proxy WHERE id IN (" + idList + ")" + tenant_.andSql());
  for (long id : ids) RedisUtil::hdel(ProxyRedisKeys::kConfigs, std::to_string(id));
  publishConfigChanged();
}

// ========== 分组管理 ==========

Json::Value ProxyPoolService::listGroups() {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, tenant_id, name, description, status, sort, transport_config, create_time, update_time, remark "
      "FROM biz_proxy_group WHERE 1=1" + tenant_.andSql() + " ORDER BY sort ASC, id ASC");
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(groupRowToJson(row));
  Json::Value out(Json::objectValue);
  out["rows"] = rows;
  return out;
}

Json::Value ProxyPoolService::createGroup(const Json::Value& body, const std::string& userName) {
  validateTransport(body["transportConfig"]);
  std::string now = DbUtil::utcNow();
  std::string tc = has(body, "transportConfig") ? sanitizeTransportConfigJson(body["transportConfig"]) : "";
  std::string sql =
      "INSERT INTO biz_proxy_group (tenant_id, name, description, status, sort, transport_config, create_by, update_by, "
      "create_time, update_time) VALUES (" +
      std::to_string(tenant_.insertId()) + ", " + DbUtil::quote(js(body, "name")) + ", " + DbUtil::quote(js(body, "description")) + ", " +
      std::to_string(ji(body, "status", 1)) + ", " + std::to_string(ji(body, "sort", 0)) + ", " +
      (tc.empty() ? std::string("NULL") : DbUtil::quote(tc)) + ", " + DbUtil::quote(userName) + ", " +
      DbUtil::quote(userName) + ", " + DbUtil::quote(now) + ", " + DbUtil::quote(now) + ")";
  Result r = DbUtil::db()->execSqlSync(sql);
  long id = r.insertId();
  // Redis groups Hash 增量
  Json::Value gc(Json::objectValue);
  gc["id"] = id;
  gc["tenantId"] = tenant_.insertId();
  gc["name"] = js(body, "name");
  gc["status"] = static_cast<int>(ji(body, "status", 1));
  if (!tc.empty()) {
    Json::Reader reader;
    reader.parse(tc, gc["transportConfig"]);
  }
  RedisUtil::hset(ProxyRedisKeys::kGroups, std::to_string(id), toCompactJson(gc));
  publishConfigChanged();
  Json::Value out(Json::objectValue);
  out["id"] = id;
  out["message"] = "创建成功";
  return out;
}

void ProxyPoolService::updateGroup(long id, const Json::Value& body, const std::string& userName) {
  requireGroup(id);
  validateTransport(body["transportConfig"]);
  std::string sets;
  if (has(body, "name")) sets += "name = " + DbUtil::quote(js(body, "name")) + ", ";
  if (has(body, "description")) sets += "description = " + DbUtil::quote(js(body, "description")) + ", ";
  if (has(body, "status")) sets += "status = " + std::to_string(ji(body, "status")) + ", ";
  if (has(body, "sort")) sets += "sort = " + std::to_string(ji(body, "sort")) + ", ";
  if (has(body, "transportConfig")) {
    std::string tc = sanitizeTransportConfigJson(body["transportConfig"]);
    sets += "transport_config = " + (tc.empty() ? std::string("NULL") : DbUtil::quote(tc)) + ", ";
  }
  sets += "update_by = " + DbUtil::quote(userName) + ", update_time = " + DbUtil::quote(DbUtil::utcNow());
  DbUtil::db()->execSqlSync("UPDATE biz_proxy_group SET " + sets + " WHERE id = " + std::to_string(id) + tenant_.andSql());
  // Redis groups Hash 同步
  Result g = DbUtil::db()->execSqlSync("SELECT id, tenant_id, name, status, transport_config FROM biz_proxy_group WHERE id = ?" + tenant_.andSql(), id);
  if (!g.empty()) {
    Json::Value gc(Json::objectValue);
    gc["id"] = g[0]["id"].as<long>();
    gc["tenantId"] = g[0]["tenant_id"].as<int>();
    gc["name"] = g[0]["name"].as<std::string>();
    gc["status"] = g[0]["status"].as<int>();
    Json::Value tc = parseJsonCol(g[0]["transport_config"]);
    if (!tc.isNull()) gc["transportConfig"] = tc;
    RedisUtil::hset(ProxyRedisKeys::kGroups, std::to_string(id), toCompactJson(gc));
  }
  publishConfigChanged();
}

void ProxyPoolService::deleteGroup(long id) {
  requireGroup(id);
  auto db = DbUtil::db();
  // 受影响代理（更新其 groupIds）
  Result affected = db->execSqlSync("SELECT proxy_id FROM biz_proxy_group_rel WHERE group_id = ?" + tenant_.andSql(), id);
  db->execSqlSync("DELETE FROM biz_proxy_group_rel WHERE group_id = ?" + tenant_.andSql(), id);
  db->execSqlSync("DELETE FROM biz_proxy_group WHERE id = ?" + tenant_.andSql(), id);
  RedisUtil::hdel(ProxyRedisKeys::kGroups, std::to_string(id));
  RedisUtil::del(ProxyRedisKeys::groupMembers(id));
  for (const auto& a : affected) syncProxyToRedis(a["proxy_id"].as<long>());
  publishConfigChanged();
}

// ========== 代理-分组关联 ==========

std::vector<long> ProxyPoolService::getProxyGroupIds(long proxyId) {
  findById(proxyId);
  Result r = DbUtil::db()->execSqlSync("SELECT group_id FROM biz_proxy_group_rel WHERE proxy_id = ?" + tenant_.andSql(), proxyId);
  std::vector<long> ids;
  for (const auto& row : r) ids.push_back(row["group_id"].as<long>());
  return ids;
}

Json::Value ProxyPoolService::batchGetProxyGroups(const std::vector<long>& proxyIds) {
  Json::Value out(Json::objectValue);
  if (proxyIds.empty()) return out;
  requireProxyIds(proxyIds);
  Result r = DbUtil::db()->execSqlSync(
      "SELECT proxy_id, group_id FROM biz_proxy_group_rel WHERE proxy_id IN (" + DbUtil::joinIds(proxyIds) + ")" + tenant_.andSql());
  for (const auto& row : r) {
    std::string pid = std::to_string(row["proxy_id"].as<long>());
    if (!out.isMember(pid)) out[pid] = Json::Value(Json::arrayValue);
    out[pid].append(row["group_id"].as<long>());
  }
  return out;
}

void ProxyPoolService::setProxyGroups(long proxyId, const std::vector<long>& groupIds) {
  auto db = DbUtil::db();
  // 锁内校验代理存在
  findById(proxyId);

  // 旧分组（清 Redis members 用）
  Result oldRels = db->execSqlSync("SELECT group_id FROM biz_proxy_group_rel WHERE proxy_id = ?" + tenant_.andSql(), proxyId);
  std::vector<long> oldGroupIds;
  for (const auto& rel : oldRels) oldGroupIds.push_back(rel["group_id"].as<long>());

  // 去重
  std::vector<long> uniqueIds;
  for (long gid : groupIds)
    if (std::find(uniqueIds.begin(), uniqueIds.end(), gid) == uniqueIds.end()) uniqueIds.push_back(gid);

  // 校验目标分组存在
  if (!uniqueIds.empty()) {
    Result g = db->execSqlSync("SELECT id FROM biz_proxy_group WHERE id IN (" + DbUtil::joinIds(uniqueIds) + ")" + tenant_.andSql());
    if (static_cast<size_t>(g.size()) != uniqueIds.size()) tenant_.notFound();
  }

  // MySQL: delete + insert
  db->execSqlSync("DELETE FROM biz_proxy_group_rel WHERE proxy_id = ?" + tenant_.andSql(), proxyId);
  std::string now = DbUtil::utcNow();
  for (long gid : uniqueIds) {
    db->execSqlSync(
        "INSERT INTO biz_proxy_group_rel (tenant_id, proxy_id, group_id, create_time, update_time) VALUES (?, ?, ?, ?, ?)",
        tenant_.insertId(), proxyId, gid, now, now);
  }
  // Redis members 原子更新（SREM 旧 / SADD 新）
  for (long gid : oldGroupIds)
    if (std::find(uniqueIds.begin(), uniqueIds.end(), gid) == uniqueIds.end())
      RedisUtil::srem(ProxyRedisKeys::groupMembers(gid), std::to_string(proxyId));
  for (long gid : uniqueIds)
    if (std::find(oldGroupIds.begin(), oldGroupIds.end(), gid) == oldGroupIds.end())
      RedisUtil::sadd(ProxyRedisKeys::groupMembers(gid), std::to_string(proxyId));
  syncProxyToRedis(proxyId);
  publishConfigChanged();
}

// ========== 传输层配置 ==========

Json::Value ProxyPoolService::getTransportConfig() {
  Result r = DbUtil::db()->execSqlSync("SELECT config_json FROM biz_proxy_config WHERE config_key = 'transport'" + tenant_.configAndSql());
  if (r.empty() || r[0]["config_json"].isNull()) return Json::Value(Json::objectValue);
  Json::Value v = parseJsonCol(r[0]["config_json"]);
  return v.isObject() ? v : Json::Value(Json::objectValue);
}

Json::Value ProxyPoolService::updateTransportConfig(const Json::Value& partial) {
  validateTransport(partial);
  Json::Value merged = getTransportConfig();
  if (partial.isObject())
    for (const auto& k : partial.getMemberNames())
      if (!partial[k].isNull()) merged[k] = partial[k];
  std::string json = toCompactJson(merged);
  std::string now = DbUtil::utcNow();
  auto db = DbUtil::db();
  Result r = db->execSqlSync("SELECT id FROM biz_proxy_config WHERE config_key = 'transport'" + tenant_.configAndSql());
  if (!r.empty()) {
    db->execSqlSync("UPDATE biz_proxy_config SET config_json = ?, update_time = ? WHERE id = ?" + tenant_.configAndSql(), json, now,
                    r[0]["id"].as<long>());
  } else {
    db->execSqlSync(
        "INSERT INTO biz_proxy_config (tenant_id, config_key, config_value, description, config_json, create_time, update_time) "
        "VALUES (?, 'transport', '', '传输层配置', ?, ?, ?)",
        tenant_.insertId(), json, now, now);
  }
  publishConfigChanged();
  return merged;
}

// ========== 健康检查配置 ==========

Json::Value ProxyPoolService::getHealthCheckConfig() {
  Result r = DbUtil::db()->execSqlSync("SELECT config_json FROM biz_proxy_config WHERE config_key = 'health_check'" + tenant_.configAndSql());
  Json::Value out(Json::objectValue);
  out["cronEnabled"] = true;  // 默认开
  if (!r.empty() && !r[0]["config_json"].isNull()) {
    Json::Value v = parseJsonCol(r[0]["config_json"]);
    if (v.isObject() && v.isMember("cronEnabled") && v["cronEnabled"].isBool()) out["cronEnabled"] = v["cronEnabled"];
  }
  return out;
}

Json::Value ProxyPoolService::updateHealthCheckConfig(const Json::Value& partial) {
  Json::Value current = getHealthCheckConfig();
  if (partial.isObject() && partial.isMember("cronEnabled") && partial["cronEnabled"].isBool())
    current["cronEnabled"] = partial["cronEnabled"];
  std::string json = toCompactJson(current);
  std::string now = DbUtil::utcNow();
  auto db = DbUtil::db();
  Result r = db->execSqlSync("SELECT id FROM biz_proxy_config WHERE config_key = 'health_check'" + tenant_.configAndSql());
  if (!r.empty()) {
    db->execSqlSync("UPDATE biz_proxy_config SET config_json = ?, update_time = ? WHERE id = ?" + tenant_.configAndSql(), json, now,
                    r[0]["id"].as<long>());
  } else {
    db->execSqlSync(
        "INSERT INTO biz_proxy_config (tenant_id, config_key, config_value, description, config_json, create_time, update_time) "
        "VALUES (?, 'health_check', '', '健康检查配置', ?, ?, ?)",
        tenant_.insertId(), json, now, now);
  }
  publishConfigChanged();
  return current;
}

// ========== 路由表调试 ==========

Json::Value ProxyPoolService::getRouteStats() {
  Json::Value out(Json::objectValue);
  out["workerId"] = std::string("cpp");
  auto v = RedisUtil::get(ProxyRedisKeys::kRouteVersion);
  out["version"] = v ? std::stol(*v) : 0;
  // cpp 不维护内存路由表（无请求热路径），返回 Redis 侧规模
  auto db = DbUtil::db();
  out["configCount"] = db->execSqlSync("SELECT COUNT(*) AS cnt FROM biz_proxy WHERE 1=1" + tenant_.andSql())[0]["cnt"].as<Json::Int64>();
  out["groupCount"] = db->execSqlSync("SELECT COUNT(*) AS cnt FROM biz_proxy_group WHERE 1=1" + tenant_.andSql())[0]["cnt"].as<Json::Int64>();
  return out;
}

void ProxyPoolService::requireProxyIds(const std::vector<long>& ids) {
  std::set<long> unique(ids.begin(), ids.end());
  if (unique.empty()) return;
  std::vector<long> values(unique.begin(), unique.end());
  auto rows = DbUtil::db()->execSqlSync("SELECT id FROM biz_proxy WHERE id IN (" + DbUtil::joinIds(values) + ")" + tenant_.andSql());
  if (rows.size() != unique.size()) tenant_.notFound();
}

void ProxyPoolService::requireGroup(long id) {
  auto rows = DbUtil::db()->execSqlSync("SELECT id FROM biz_proxy_group WHERE id = ?" + tenant_.andSql(), id);
  if (rows.empty()) tenant_.notFound();
}

void ProxyPoolService::validateReferences(const Json::Value& body) {
  if (ji(body, "backupProxyId") > 0) findById(ji(body, "backupProxyId"));
  validateTransport(body["transportConfig"]);
}

void ProxyPoolService::validateTransport(const Json::Value& transport) {
  if (transport.isObject() && ji(transport, "tlsFingerprintProfileId") > 0)
    TlsFingerprintService::findById(ji(transport, "tlsFingerprintProfileId"), tenant_);
}
