#include "modules/system/DictService.h"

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

// 字典类型行 → JSON
Json::Value typeRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["dictId"] = row["dict_id"].as<long>();
  o["dictName"] = row["dict_name"].as<std::string>();
  o["dictType"] = row["dict_type"].as<std::string>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}

// 字典数据行 → JSON
Json::Value dataRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["dictCode"] = row["dict_data"].as<long>();
  o["dictSort"] = row["dict_sort"].as<int>();
  o["dictLabel"] = row["dict_label"].as<std::string>();
  o["dictValue"] = row["dict_value"].as<std::string>();
  o["cssClass"] = row["css_class"].isNull() ? "" : row["css_class"].as<std::string>();
  o["listClass"] = row["list_class"].isNull() ? "" : row["list_class"].as<std::string>();
  o["isDefault"] = row["is_default"].as<std::string>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}
}  // namespace

bool DictService::existsByDictType(const std::string& dictType, long excludeDictId) {
  std::string sql = "SELECT dict_id FROM sys_dict_type WHERE dict_type = " + DbUtil::quote(dictType);
  if (excludeDictId) sql += " AND dict_id <> " + std::to_string(excludeDictId);
  return !DbUtil::db()->execSqlSync(sql).empty();
}

void DictService::addOrUpdateType(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long dictId = ji(body, "dictId", 0);
  bool isUpdate = dictId != 0;
  std::string dictType = js(body, "dictType");
  if (existsByDictType(dictType, dictId)) throw ApiException(I18n::t("common.fail", lang), 500);  // 字典类型已存在

  std::string now = DbUtil::utcNow();
  auto db = DbUtil::db();
  if (isUpdate) {
    db->execSqlSync(
        "UPDATE sys_dict_type SET dict_name=?, dict_type=?, status=?, remark=?, update_by=?, update_time=? "
        "WHERE dict_id=?",
        js(body, "dictName"), dictType, js(body, "status", "0"), js(body, "remark"), userName, now, dictId);
  } else {
    db->execSqlSync(
        "INSERT INTO sys_dict_type (dict_name, dict_type, status, remark, create_by, update_by, create_time, "
        "update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
        js(body, "dictName"), dictType, js(body, "status", "0"), js(body, "remark"), userName, userName, now, now);
  }
}

Json::Value DictService::typeList(const std::string& dictName, const std::string& dictType, const std::string& status,
                                  long skip, long take) {
  std::string where = "1=1";
  if (!dictName.empty()) where += " AND dict_name LIKE " + DbUtil::quote("%" + dictName + "%");
  if (!dictType.empty()) where += " AND dict_type LIKE " + DbUtil::quote("%" + dictType + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sys_dict_type WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT dict_id, dict_name, dict_type, status, create_time, create_by, remark FROM sys_dict_type WHERE " +
      where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(typeRow(row));
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value DictService::typeAll() {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT dict_id, dict_name, dict_type, status, create_time, create_by, remark FROM sys_dict_type "
      "ORDER BY create_time ASC");
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(typeRow(row));
  return rows;
}

Json::Value DictService::findTypeById(long dictId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT dict_id, dict_name, dict_type, status, create_time, create_by, remark FROM sys_dict_type "
      "WHERE dict_id = ?",
      dictId);
  if (r.empty()) return Json::Value(Json::nullValue);
  return typeRow(r[0]);
}

void DictService::deleteTypes(const std::vector<long>& dictIds) {
  const std::string lang = Env::get().i18nDefaultLang;
  if (dictIds.empty()) return;
  auto db = DbUtil::db();
  // 存在字典值的类型不可删（对齐 NestJS deleteByDictIdArr）
  for (long dictId : dictIds) {
    Result c = db->execSqlSync("SELECT COUNT(*) AS total FROM sys_dict_data WHERE dict_type_dict_id = ?", dictId);
    if (c[0]["total"].as<long>() > 0) throw ApiException(I18n::t("common.fail", lang), 500);  // 存在字典值，请先删除
  }
  db->execSqlSync("DELETE FROM sys_dict_type WHERE dict_id IN (" + DbUtil::joinIds(dictIds) + ")");
}

bool DictService::existsByTypeValue(const std::string& dictType, const std::string& dictValue, long excludeDictCode) {
  std::string sql =
      "SELECT dd.dict_data FROM sys_dict_data dd INNER JOIN sys_dict_type dt ON dt.dict_id = dd.dict_type_dict_id "
      "AND dt.dict_type = " +
      DbUtil::quote(dictType) + " WHERE dd.dict_value = " + DbUtil::quote(dictValue);
  if (excludeDictCode) sql += " AND dd.dict_data <> " + std::to_string(excludeDictCode);
  return !DbUtil::db()->execSqlSync(sql).empty();
}

void DictService::addOrUpdateData(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long dictCode = ji(body, "dictCode", 0);
  bool isUpdate = dictCode != 0;
  std::string dictType = js(body, "dictType");
  std::string dictValue = js(body, "dictValue");
  if (existsByTypeValue(dictType, dictValue, dictCode))
    throw ApiException(I18n::t("common.fail", lang), 500);  // 数据键值已存在

  // 程序关联：按 dictType 查所属类型 id
  Result tr = DbUtil::db()->execSqlSync("SELECT dict_id FROM sys_dict_type WHERE dict_type = ?", dictType);
  if (tr.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 字典类型不存在
  long dictTypeId = tr[0]["dict_id"].as<long>();

  std::string now = DbUtil::utcNow();
  auto db = DbUtil::db();
  if (isUpdate) {
    db->execSqlSync(
        "UPDATE sys_dict_data SET dict_sort=?, dict_label=?, dict_value=?, css_class=?, list_class=?, is_default=?, "
        "status=?, remark=?, update_by=?, update_time=? WHERE dict_data=?",
        ji(body, "dictSort"), js(body, "dictLabel"), dictValue, js(body, "cssClass"), js(body, "listClass"),
        js(body, "isDefault", "N"), js(body, "status", "0"), js(body, "remark"), userName, now, dictCode);
  } else {
    db->execSqlSync(
        "INSERT INTO sys_dict_data (dict_sort, dict_label, dict_value, css_class, list_class, is_default, status, "
        "dict_type_dict_id, remark, create_by, update_by, create_time, update_time) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        ji(body, "dictSort"), js(body, "dictLabel"), dictValue, js(body, "cssClass"), js(body, "listClass"),
        js(body, "isDefault", "N"), js(body, "status", "0"), dictTypeId, js(body, "remark"), userName, userName, now,
        now);
  }
}

Json::Value DictService::dataList(const std::string& dictType, const std::string& dictLabel, const std::string& status,
                                  long skip, long take) {
  std::string where = "dt.dict_type = " + DbUtil::quote(dictType);
  if (!dictLabel.empty()) where += " AND dd.dict_label LIKE " + DbUtil::quote("%" + dictLabel + "%");
  if (!status.empty()) where += " AND dd.status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  std::string from =
      " FROM sys_dict_data dd INNER JOIN sys_dict_type dt ON dt.dict_id = dd.dict_type_dict_id WHERE " + where;
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total" + from);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT dd.dict_data, dd.dict_sort, dd.dict_label, dd.dict_value, dd.css_class, dd.list_class, dd.is_default, "
      "dd.status, dd.create_time, dd.create_by, dd.remark" +
      from + " ORDER BY dd.dict_sort ASC, dd.create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(dataRow(row));
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value DictService::findDataById(long dictCode) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT dd.dict_data, dd.dict_sort, dd.dict_label, dd.dict_value, dd.css_class, dd.list_class, dd.is_default, "
      "dd.status, dd.create_time, dd.create_by, dd.remark, dt.dict_type FROM sys_dict_data dd "
      "INNER JOIN sys_dict_type dt ON dt.dict_id = dd.dict_type_dict_id WHERE dd.dict_data = ?",
      dictCode);
  if (r.empty()) return Json::Value(Json::nullValue);
  Json::Value o = dataRow(r[0]);
  o["dictType"] = r[0]["dict_type"].as<std::string>();
  return o;
}

void DictService::deleteData(const std::vector<long>& dictCodes) {
  if (dictCodes.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM sys_dict_data WHERE dict_data IN (" + DbUtil::joinIds(dictCodes) + ")");
}

Json::Value DictService::getDictDataByDictType(const std::string& dictType) {
  auto cached = RedisUtil::get(RedisKeys::sysDict(dictType));
  if (cached) {
    Json::Value arr;
    Json::Reader reader;
    if (reader.parse(*cached, arr) && arr.isArray()) return arr;
  }
  // 未命中：查启用字典数据（类型也须启用），回填缓存（无 TTL，对齐 NestJS）
  Result r = DbUtil::db()->execSqlSync(
      "SELECT dd.dict_data, dd.dict_sort, dd.dict_label, dd.dict_value, dd.css_class, dd.list_class, dd.is_default, "
      "dd.status, dd.create_time, dd.create_by, dd.remark FROM sys_dict_data dd "
      "INNER JOIN sys_dict_type dt ON dt.dict_id = dd.dict_type_dict_id AND dt.status = '0' AND dt.dict_type = ? "
      "WHERE dd.status = '0' ORDER BY dd.dict_sort ASC",
      dictType);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(dataRow(row));
  Json::StreamWriterBuilder wb;
  wb["indentation"] = "";
  RedisUtil::set(RedisKeys::sysDict(dictType), Json::writeString(wb, rows));
  return rows;
}

void DictService::refreshCache() { RedisUtil::scanDel(RedisKeys::kSysDictPattern); }
