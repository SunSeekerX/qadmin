#include "modules/system/TenantService.h"

#include <drogon/drogon.h>

#include <set>

#include "common/BcryptUtil.h"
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
Json::Value tenantRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["tenantId"] = row["tenant_id"].as<long>();
  o["name"] = row["name"].as<std::string>();
  o["contactName"] = row["contact_name"].as<std::string>();
  o["contactMobile"] = row["contact_mobile"].as<std::string>();
  o["website"] = row["website"].isNull() ? "" : row["website"].as<std::string>();
  o["contactUserId"] = row["contact_user_id"].isNull() ? Json::Value(Json::nullValue)
                                                       : Json::Value(row["contact_user_id"].as<long>());
  o["status"] = row["status"].as<std::string>();
  o["packageId"] = row["package_id"].as<long>();
  o["expireTime"] = row["expire_time"].isNull() ? "" : row["expire_time"].as<std::string>();
  o["accountCount"] = row["account_count"].as<int>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}
}  // namespace

bool TenantService::existsByName(const std::string& name, long excludeTenantId) {
  std::string sql = "SELECT tenant_id FROM sys_tenant WHERE del_flag = '0' AND name = " + DbUtil::quote(name);
  if (excludeTenantId) sql += " AND tenant_id <> " + std::to_string(excludeTenantId);
  return !DbUtil::db()->execSqlSync(sql).empty();
}

bool TenantService::existsByWebsite(const std::string& website, long excludeTenantId) {
  if (website.empty()) return false;
  std::string sql = "SELECT tenant_id FROM sys_tenant WHERE del_flag = '0' AND website = " + DbUtil::quote(website);
  if (excludeTenantId) sql += " AND tenant_id <> " + std::to_string(excludeTenantId);
  return !DbUtil::db()->execSqlSync(sql).empty();
}

Json::Value TenantService::list(const std::string& name, const std::string& status, long skip, long take) {
  std::string where = "del_flag = '0'";
  if (!name.empty()) where += " AND name LIKE " + DbUtil::quote("%" + name + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sys_tenant WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT tenant_id, name, contact_name, contact_mobile, website, contact_user_id, status, package_id, "
      "expire_time, account_count, create_time, create_by, remark FROM sys_tenant WHERE " +
      where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(tenantRow(row));
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value TenantService::findById(long tenantId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT tenant_id, name, contact_name, contact_mobile, website, contact_user_id, status, package_id, "
      "expire_time, account_count, create_time, create_by, remark FROM sys_tenant WHERE tenant_id = ? "
      "AND del_flag = '0'",
      tenantId);
  if (r.empty()) return Json::Value(Json::nullValue);
  return tenantRow(r[0]);
}

// 登录租户校验（对齐 NestJS validTenant）：系统租户恒合法；过期比较用 UTC datetime 字符串（DB 存 UTC，字典序==时序）
void TenantService::validTenant(long tenantId, const std::string& lang) {
  if (tenantId == kSystemTenantId) return;
  Result r = DbUtil::db()->execSqlSync(
      "SELECT name, status, expire_time FROM sys_tenant WHERE tenant_id = ? AND del_flag = '0'", tenantId);
  if (r.empty()) throw I18n::bizError("TENANT_NOT_EXIST", lang);
  std::string name = r[0]["name"].as<std::string>();
  if (r[0]["status"].as<std::string>() == "1") throw I18n::bizErrorWith("TENANT_DISABLED", lang, {{"name", name}});
  if (!r[0]["expire_time"].isNull() && r[0]["expire_time"].as<std::string>() < DbUtil::utcNow())
    throw I18n::bizErrorWith("TENANT_EXPIRED", lang, {{"name", name}});
}

Json::Value TenantService::getSimpleList() {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT tenant_id, name FROM sys_tenant WHERE del_flag = '0' AND status = '0' ORDER BY create_time ASC");
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["tenantId"] = row["tenant_id"].as<long>();
    o["name"] = row["name"].as<std::string>();
    rows.append(o);
  }
  return rows;
}

long TenantService::getTenantIdByWebsite(const std::string& website) {
  if (website.empty()) return 0;
  Result r = DbUtil::db()->execSqlSync(
      "SELECT tenant_id FROM sys_tenant WHERE website = ? AND del_flag = '0' AND status = '0' "
      "ORDER BY tenant_id ASC LIMIT 1",
      website);
  return r.empty() ? 0 : r[0]["tenant_id"].as<long>();
}

long TenantService::getTenantIdByName(const std::string& name) {
  if (name.empty()) return 0;
  Result r = DbUtil::db()->execSqlSync(
      "SELECT tenant_id FROM sys_tenant WHERE name = ? AND del_flag = '0' AND status = '0' LIMIT 1", name);
  return r.empty() ? 0 : r[0]["tenant_id"].as<long>();
}

long TenantService::createTenant(const Json::Value& body, const std::string& createBy) {
  const std::string lang = Env::get().i18nDefaultLang;
  std::string name = js(body, "name");
  std::string website = js(body, "website");
  if (existsByName(name, 0)) throw ApiException(I18n::t("common.fail", lang), 500);     // 租户名已存在
  if (existsByWebsite(website, 0)) throw I18n::bizError("TENANT_WEBSITE_DUP", lang);  // 域名已被绑定（应用层预检）
  long packageId = ji(body, "packageId", 0);
  auto menuIds = packageService_.validPackageMenuIds(packageId);

  std::string now = DbUtil::utcNow();
  std::string expireTime = js(body, "expireTime");
  auto db = DbUtil::db();

  // 1. 建租户记录（website/expire_time 空 → NULL）。并发下应用层预检漏判时，由 DB uk_website 兜底转友好提示
  long tenantId;
  try {
    auto tr = db->execSqlSync(
        "INSERT INTO sys_tenant (name, contact_name, contact_mobile, website, status, package_id, expire_time, "
        "account_count, del_flag, create_by, update_by, create_time, update_time, remark) "
        "VALUES (?, ?, ?, NULLIF(?, ''), ?, ?, NULLIF(?, ''), ?, '0', ?, ?, ?, ?, ?)",
        name, js(body, "contactName"), js(body, "contactMobile"), website, js(body, "status", "0"), packageId,
        expireTime, ji(body, "accountCount"), createBy, createBy, now, now, js(body, "remark"));
    tenantId = tr.insertId();
  } catch (const std::exception& e) {
    if (DbUtil::isDuplicateKey(e.what())) throw I18n::bizError("TENANT_WEBSITE_DUP", lang);
    throw;
  }

  // 2. 在新租户下建 tenant_admin 角色（用 tenant_admin 而非 admin：避免登录态被授予 *:*:* 全局旁路）
  Result rr = db->execSqlSync(
      "INSERT INTO sys_role (role_name, role_key, role_sort, data_scope, menu_check_strictly, dept_check_strictly, "
      "status, del_flag, tenant_id, create_by, update_by, create_time, update_time, remark) "
      "VALUES (?, 'tenant_admin', 0, '1', 1, 1, '0', '0', ?, ?, ?, ?, ?, ?)",
      std::string("租户管理员"), tenantId, createBy, createBy, now, now, std::string("系统自动生成"));
  long roleId = rr.insertId();
  // 角色-菜单关联（批量 insert）
  if (!menuIds.empty()) {
    std::string sql = "INSERT INTO sys_role_menu (role_id, menu_id) VALUES ";
    for (size_t i = 0; i < menuIds.size(); ++i)
      sql += (i ? "," : "") + std::string("(") + std::to_string(roleId) + "," + std::to_string(menuIds[i]) + ")";
    db->execSqlSync(sql);
  }

  // 3. 建管理员用户（bcrypt 密码，对齐 NestJS）
  std::string hashed = BcryptUtil::hashPassword(js(body, "password"));
  std::string username = js(body, "username");
  Result ur = db->execSqlSync(
      "INSERT INTO sys_user (user_name, nick_name, user_type, password, salt, status, del_flag, login_ip, "
      "allow_multi_session, tenant_id, create_by, update_by, create_time, update_time, remark) "
      "VALUES (?, ?, '00', ?, '', '0', '0', '', 0, ?, ?, ?, ?, ?, '')",
      username, username, hashed, tenantId, createBy, createBy, now, now);
  long userId = ur.insertId();
  db->execSqlSync("INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)", userId, roleId);

  // 4. 回填租户管理员用户编号
  db->execSqlSync("UPDATE sys_tenant SET contact_user_id = ?, update_time = ? WHERE tenant_id = ?", userId, now,
                  tenantId);
  return tenantId;
}

void TenantService::updateTenant(const Json::Value& body, const std::string& updateBy) {
  const std::string lang = Env::get().i18nDefaultLang;
  long tenantId = ji(body, "tenantId", 0);
  auto db = DbUtil::db();
  Result old = db->execSqlSync("SELECT package_id FROM sys_tenant WHERE tenant_id = ? AND del_flag = '0'", tenantId);
  if (old.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 租户不存在
  long oldPackageId = old[0]["package_id"].as<long>();
  if (oldPackageId == kSystemPackageId) throw ApiException(I18n::t("common.fail", lang), 500);  // 系统套餐租户不允许修改（对齐 NestJS old.packageId===PACKAGE_ID_SYSTEM）

  std::string name = js(body, "name");
  std::string website = js(body, "website");
  if (existsByName(name, tenantId)) throw ApiException(I18n::t("common.fail", lang), 500);     // 租户名已存在
  if (existsByWebsite(website, tenantId)) throw I18n::bizError("TENANT_WEBSITE_DUP", lang);  // 域名已被绑定（应用层预检）
  long packageId = ji(body, "packageId", 0);
  auto menuIds = packageService_.validPackageMenuIds(packageId);

  try {
    db->execSqlSync(
        "UPDATE sys_tenant SET name=?, contact_name=?, contact_mobile=?, website=NULLIF(?, ''), status=?, "
        "package_id=?, expire_time=NULLIF(?, ''), account_count=?, update_by=?, update_time=? WHERE tenant_id=?",
        name, js(body, "contactName"), js(body, "contactMobile"), website, js(body, "status", "0"), packageId,
        js(body, "expireTime"), ji(body, "accountCount"), updateBy, DbUtil::utcNow(), tenantId);
  } catch (const std::exception& e) {
    if (DbUtil::isDuplicateKey(e.what())) throw I18n::bizError("TENANT_WEBSITE_DUP", lang);
    throw;
  }

  if (oldPackageId != packageId) updateTenantRoleMenu(tenantId, menuIds);
}

void TenantService::deleteTenant(const std::vector<long>& tenantIds, const std::string& updateBy) {
  const std::string lang = Env::get().i18nDefaultLang;
  if (tenantIds.empty()) return;
  auto db = DbUtil::db();
  for (long tenantId : tenantIds) {
    Result r = db->execSqlSync("SELECT package_id FROM sys_tenant WHERE tenant_id = ? AND del_flag = '0'", tenantId);
    if (!r.empty() && r[0]["package_id"].as<long>() == kSystemPackageId)
      throw ApiException(I18n::t("common.fail", lang), 500);  // 系统套餐租户不允许删除（对齐 NestJS tenant.packageId===PACKAGE_ID_SYSTEM）
  }
  db->execSqlSync("UPDATE sys_tenant SET del_flag = '2', update_by = " + DbUtil::quote(updateBy) +
                  ", update_time = " + DbUtil::quote(DbUtil::utcNow()) + " WHERE tenant_id IN (" +
                  DbUtil::joinIds(tenantIds) + ")");
}

void TenantService::updateTenantRoleMenu(long tenantId, const std::vector<long>& menuIds) {
  auto db = DbUtil::db();
  // 只保留存在的菜单 id（防悬空），admin 角色用此全集，其他角色取交集
  std::set<long> allowed;
  if (!menuIds.empty()) {
    Result valid = db->execSqlSync("SELECT menu_id FROM sys_menu WHERE menu_id IN (" + DbUtil::joinIds(menuIds) + ")");
    for (const auto& row : valid) allowed.insert(row["menu_id"].as<long>());
  }
  std::string now = DbUtil::utcNow();

  Result roles = db->execSqlSync(
      "SELECT role_id, role_key FROM sys_role WHERE tenant_id = ? AND del_flag = '0'", tenantId);
  for (const auto& role : roles) {
    long roleId = role["role_id"].as<long>();
    std::vector<long> newMenuIds;
    if (role["role_key"].as<std::string>() == "tenant_admin") {
      newMenuIds.assign(allowed.begin(), allowed.end());
    } else {
      Result cur = db->execSqlSync("SELECT menu_id FROM sys_role_menu WHERE role_id = ?", roleId);
      for (const auto& row : cur) {
        long mid = row["menu_id"].as<long>();
        if (allowed.count(mid)) newMenuIds.push_back(mid);
      }
    }
    db->execSqlSync("DELETE FROM sys_role_menu WHERE role_id = ?", roleId);
    if (!newMenuIds.empty()) {
      std::string sql = "INSERT INTO sys_role_menu (role_id, menu_id) VALUES ";
      for (size_t i = 0; i < newMenuIds.size(); ++i)
        sql += (i ? "," : "") + std::string("(") + std::to_string(roleId) + "," + std::to_string(newMenuIds[i]) + ")";
      db->execSqlSync(sql);
    }
    db->execSqlSync("UPDATE sys_role SET update_time = ? WHERE role_id = ?", now, roleId);
  }
}

void TenantService::onPackageMenuChange(long packageId, const std::vector<long>& menuIds) {
  Result tenants =
      DbUtil::db()->execSqlSync("SELECT tenant_id FROM sys_tenant WHERE package_id = ? AND del_flag = '0'", packageId);
  for (const auto& row : tenants) updateTenantRoleMenu(row["tenant_id"].as<long>(), menuIds);
}

long TenantService::countByPackageId(long packageId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT COUNT(*) AS total FROM sys_tenant WHERE package_id = ? AND del_flag = '0'", packageId);
  return r[0]["total"].as<long>();
}
