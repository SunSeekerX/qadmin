#include "modules/system/UiPrefService.h"

#include <drogon/drogon.h>

#include "common/DbUtil.h"

using drogon::orm::Result;

namespace {
Json::Value parseObject(const std::string& raw) {
  Json::Value obj(Json::objectValue);
  if (raw.empty()) return obj;
  Json::Value parsed;
  Json::Reader reader;
  if (reader.parse(raw, parsed) && parsed.isObject()) return parsed;
  return obj;
}
}  // namespace

Json::Value UiPrefService::getPagination(long userId) {
  Result r = DbUtil::db()->execSqlSync("SELECT pagination FROM sys_ui_pref WHERE user_id = ?", userId);
  if (r.empty() || r[0]["pagination"].isNull()) return Json::Value(Json::objectValue);
  return parseObject(r[0]["pagination"].as<std::string>());
}

void UiPrefService::setPagination(long userId, const std::string& key, long size) {
  auto db = DbUtil::db();
  std::string now = DbUtil::utcNow();
  Result r = db->execSqlSync("SELECT id, pagination FROM sys_ui_pref WHERE user_id = ?", userId);

  Json::Value map(Json::objectValue);
  if (!r.empty() && !r[0]["pagination"].isNull()) map = parseObject(r[0]["pagination"].as<std::string>());
  map[key] = static_cast<Json::Int64>(size);
  Json::StreamWriterBuilder wb;
  wb["indentation"] = "";
  std::string json = Json::writeString(wb, map);

  if (r.empty()) {
    db->execSqlSync(
        "INSERT INTO sys_ui_pref (user_id, pagination, create_time, update_time) VALUES (?, ?, ?, ?)", userId, json,
        now, now);
  } else {
    db->execSqlSync("UPDATE sys_ui_pref SET pagination = ?, update_time = ? WHERE id = ?", json,
                    now, r[0]["id"].as<long>());
  }
}

Json::Value UiPrefService::parsePageSizes(const std::string& configValue) {
  Json::Value parsed;
  Json::Reader reader;
  if (!reader.parse(configValue, parsed) || !parsed.isArray() || parsed.empty()) return Json::Value(Json::nullValue);
  for (const auto& v : parsed) {
    if (!v.isIntegral() || v.asInt64() <= 0) return Json::Value(Json::nullValue);
  }
  return parsed;
}
