#include "modules/system/ConfigService.h"

#include <drogon/drogon.h>

#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "common/I18nCatalog.h"
#include "common/DbUtil.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}
long ji(const Json::Value& b, const char* k, long def = 0) {
  return b.isMember(k) && !b[k].isNull() ? b[k].asInt64() : def;
}
}  // namespace

bool ConfigService::existsByConfigKey(const std::string& configKey, long excludeConfigId) {
  std::string sql = "SELECT config_id FROM sys_config WHERE config_key = " + DbUtil::quote(configKey);
  if (excludeConfigId) sql += " AND config_id <> " + std::to_string(excludeConfigId);
  return !DbUtil::db()->execSqlSync(sql).empty();
}

void ConfigService::broadcastConfigChange() {
  long version = RedisUtil::incr(RedisKeys::kConfigVersion);
  RedisUtil::publish(RedisKeys::kConfigRefreshChannel, std::to_string(version));
}

void ConfigService::addOrUpdate(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long configId = ji(body, "configId", 0);
  bool isUpdate = configId != 0;
  std::string configKey = js(body, "configKey");
  // 编辑前取旧键名，键名变更时连旧缓存一并失效
  std::string oldKey;
  if (isUpdate) {
    Result r = DbUtil::db()->execSqlSync("SELECT config_key FROM sys_config WHERE config_id = ?", configId);
    if (!r.empty()) oldKey = r[0]["config_key"].as<std::string>();
  }
  if (existsByConfigKey(configKey, configId)) throw ApiException(I18n::t("common.fail", lang), 500);  // 参数键值已存在

  std::string now = DbUtil::utcNow();
  auto db = DbUtil::db();
  if (isUpdate) {
    db->execSqlSync(
        "UPDATE sys_config SET config_name=?, config_key=?, config_value=?, config_type=?, remark=?, "
        "update_by=?, update_time=? WHERE config_id=?",
        js(body, "configName"), configKey, js(body, "configValue"), js(body, "configType", "N"), js(body, "remark"),
        userName, now, configId);
  } else {
    db->execSqlSync(
        "INSERT INTO sys_config (config_name, config_key, config_value, config_type, remark, create_by, update_by, "
        "create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
        js(body, "configName"), configKey, js(body, "configValue"), js(body, "configType", "N"), js(body, "remark"),
        userName, userName, now, now);
  }

  if (!oldKey.empty() && oldKey != configKey) RedisUtil::del(RedisKeys::sysConfig(oldKey));
  RedisUtil::del(RedisKeys::sysConfig(configKey));
  broadcastConfigChange();
}

Json::Value ConfigService::list(const std::string& configName, const std::string& configKey,
                                const std::string& configType, long skip, long take) {
  std::string where = "1=1";
  if (!configName.empty()) where += " AND config_name LIKE " + DbUtil::quote("%" + configName + "%");
  if (!configKey.empty()) where += " AND config_key LIKE " + DbUtil::quote("%" + configKey + "%");
  if (!configType.empty()) where += " AND config_type = " + DbUtil::quote(configType);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sys_config WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT config_id, config_name, config_key, config_value, config_type, create_time, create_by, remark "
      "FROM sys_config WHERE " +
      where + " ORDER BY config_id ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["configId"] = row["config_id"].as<long>();
    o["configName"] = row["config_name"].as<std::string>();
    o["configKey"] = row["config_key"].as<std::string>();
    o["configValue"] = row["config_value"].as<std::string>();
    o["configType"] = row["config_type"].as<std::string>();
    o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    o["createBy"] = row["create_by"].as<std::string>();
    o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
    rows.append(o);
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value ConfigService::findById(long configId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT config_id, config_name, config_key, config_value, config_type, create_time, create_by, remark "
      "FROM sys_config WHERE config_id = ?",
      configId);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value o(Json::objectValue);
  o["configId"] = row["config_id"].as<long>();
  o["configName"] = row["config_name"].as<std::string>();
  o["configKey"] = row["config_key"].as<std::string>();
  o["configValue"] = row["config_value"].as<std::string>();
  o["configType"] = row["config_type"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}

void ConfigService::remove(const std::vector<long>& configIds) {
  if (configIds.empty()) return;
  auto db = DbUtil::db();
  // 删前取键名以失效缓存
  Result keys = db->execSqlSync("SELECT config_key FROM sys_config WHERE config_id IN (" +
                                DbUtil::joinIds(configIds) + ")");
  db->execSqlSync("DELETE FROM sys_config WHERE config_id IN (" + DbUtil::joinIds(configIds) + ")");
  for (const auto& row : keys) RedisUtil::del(RedisKeys::sysConfig(row["config_key"].as<std::string>()));
  broadcastConfigChange();
}

std::string ConfigService::lazyFindByConfigKey(const std::string& configKey) {
  auto cached = RedisUtil::get(RedisKeys::sysConfig(configKey));
  if (cached) return *cached;
  Result r = DbUtil::db()->execSqlSync("SELECT config_value FROM sys_config WHERE config_key = ?", configKey);
  std::string value = r.empty() ? "" : r[0]["config_value"].as<std::string>();
  RedisUtil::set(RedisKeys::sysConfig(configKey), value);
  return value;
}

void ConfigService::refreshCache() { RedisUtil::scanDel(RedisKeys::kSysConfigPattern); }
