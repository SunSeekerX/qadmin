#include "modules/system/TenantPackageService.h"

#include <drogon/drogon.h>

#include <algorithm>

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
std::vector<long> jarr(const Json::Value& b, const char* k) {
  std::vector<long> out;
  if (b.isMember(k) && b[k].isArray())
    for (const auto& v : b[k]) out.push_back(v.asInt64());
  return out;
}
// menu_ids JSON 字符串 → long 数组
std::vector<long> parseMenuIds(const std::string& raw) {
  std::vector<long> out;
  Json::Value arr;
  Json::Reader reader;
  if (reader.parse(raw, arr) && arr.isArray())
    for (const auto& v : arr) out.push_back(v.asInt64());
  return out;
}
// long 数组 → JSON 字符串（写入 menu_ids 列）
std::string menuIdsJson(const std::vector<long>& ids) {
  Json::Value arr(Json::arrayValue);
  for (long id : ids) arr.append(static_cast<Json::Int64>(id));
  Json::StreamWriterBuilder wb;
  wb["indentation"] = "";
  return Json::writeString(wb, arr);
}
Json::Value packageRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["packageId"] = row["package_id"].as<long>();
  o["name"] = row["name"].as<std::string>();
  o["status"] = row["status"].as<std::string>();
  Json::Value menuIds(Json::arrayValue);
  for (long id : parseMenuIds(row["menu_ids"].as<std::string>())) menuIds.append(static_cast<Json::Int64>(id));
  o["menuIds"] = menuIds;
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}
}  // namespace

bool TenantPackageService::existsByName(const std::string& name, long excludePackageId) {
  std::string sql =
      "SELECT package_id FROM sys_tenant_package WHERE del_flag = '0' AND name = " + DbUtil::quote(name);
  if (excludePackageId) sql += " AND package_id <> " + std::to_string(excludePackageId);
  return !DbUtil::db()->execSqlSync(sql).empty();
}

void TenantPackageService::addPackage(const Json::Value& body) {
  const std::string lang = Env::get().i18nDefaultLang;
  std::string name = js(body, "name");
  if (existsByName(name, 0)) throw ApiException(I18n::t("common.fail", lang), 500);  // 套餐名已存在
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO sys_tenant_package (name, status, menu_ids, del_flag, remark, create_time, update_time) "
      "VALUES (?, ?, ?, '0', ?, ?, ?)",
      name, js(body, "status", "0"), menuIdsJson(jarr(body, "menuIds")), js(body, "remark"), now, now);
}

void TenantPackageService::updatePackage(const Json::Value& body,
                                         const std::function<void(long, const std::vector<long>&)>& onMenuChange) {
  const std::string lang = Env::get().i18nDefaultLang;
  long packageId = ji(body, "packageId", 0);
  Result old = DbUtil::db()->execSqlSync(
      "SELECT menu_ids FROM sys_tenant_package WHERE package_id = ? AND del_flag = '0'", packageId);
  if (old.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 套餐不存在
  std::string name = js(body, "name");
  if (existsByName(name, packageId)) throw ApiException(I18n::t("common.fail", lang), 500);  // 套餐名已存在

  auto newMenuIds = jarr(body, "menuIds");
  auto oldMenuIds = parseMenuIds(old[0]["menu_ids"].as<std::string>());
  std::vector<long> a = oldMenuIds, b = newMenuIds;
  std::sort(a.begin(), a.end());
  std::sort(b.begin(), b.end());
  bool menuChanged = a != b;

  DbUtil::db()->execSqlSync(
      "UPDATE sys_tenant_package SET name=?, status=?, menu_ids=?, remark=?, update_time=? WHERE package_id=?", name,
      js(body, "status", "0"), menuIdsJson(newMenuIds), js(body, "remark"), DbUtil::utcNow(), packageId);

  if (menuChanged && onMenuChange) onMenuChange(packageId, newMenuIds);
}

Json::Value TenantPackageService::list(const std::string& name, const std::string& status, long skip, long take) {
  std::string where = "del_flag = '0'";
  if (!name.empty()) where += " AND name LIKE " + DbUtil::quote("%" + name + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sys_tenant_package WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT package_id, name, status, menu_ids, create_time, create_by, remark FROM sys_tenant_package WHERE " +
      where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(packageRow(row));
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value TenantPackageService::listEnabled() {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT package_id, name FROM sys_tenant_package WHERE del_flag = '0' AND status = '0' ORDER BY create_time ASC");
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["packageId"] = row["package_id"].as<long>();
    o["name"] = row["name"].as<std::string>();
    rows.append(o);
  }
  return rows;
}

Json::Value TenantPackageService::findById(long packageId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT package_id, name, status, menu_ids, create_time, create_by, remark FROM sys_tenant_package "
      "WHERE package_id = ? AND del_flag = '0'",
      packageId);
  if (r.empty()) return Json::Value(Json::nullValue);
  return packageRow(r[0]);
}

std::vector<long> TenantPackageService::validPackageMenuIds(long packageId) {
  const std::string lang = Env::get().i18nDefaultLang;
  Result r = DbUtil::db()->execSqlSync(
      "SELECT status, menu_ids FROM sys_tenant_package WHERE package_id = ? AND del_flag = '0'", packageId);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);            // 租户套餐不存在
  if (r[0]["status"].as<std::string>() == "1") throw ApiException(I18n::t("common.fail", lang), 500);  // 套餐已停用
  return parseMenuIds(r[0]["menu_ids"].as<std::string>());
}

void TenantPackageService::remove(const std::vector<long>& packageIds, const std::string& updateBy,
                                  const std::function<long(long)>& countInUse) {
  const std::string lang = Env::get().i18nDefaultLang;
  if (packageIds.empty()) return;
  for (long packageId : packageIds) {
    if (countInUse && countInUse(packageId) > 0)
      throw ApiException(I18n::t("common.fail", lang), 500);  // 仍被租户使用，无法删除
  }
  DbUtil::db()->execSqlSync("UPDATE sys_tenant_package SET del_flag = '2', update_by = " + DbUtil::quote(updateBy) +
                            ", update_time = " + DbUtil::quote(DbUtil::utcNow()) + " WHERE package_id IN (" +
                            DbUtil::joinIds(packageIds) + ")");
}
