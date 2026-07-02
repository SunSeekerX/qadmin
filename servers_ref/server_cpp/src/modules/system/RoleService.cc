#include "modules/system/RoleService.h"

#include <drogon/drogon.h>

#include "common/I18nCatalog.h"
#include "common/DbUtil.h"
#include "modules/login/SessionCache.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}
long ji(const Json::Value& b, const char* k, long def = 0) {
  return b.isMember(k) && !b[k].isNull() ? b[k].asInt64() : def;
}
// JSON 数组 → long 数组（menuIds/deptIds/roleIds）
std::vector<long> jarr(const Json::Value& b, const char* k) {
  std::vector<long> out;
  if (b.isMember(k) && b[k].isArray())
    for (const auto& v : b[k]) out.push_back(v.asInt64());
  return out;
}
}  // namespace

bool RoleService::isSuperAdminRole(long roleId) {
  if (roleId == 1) return true;
  // 忽略租户读 role_key（超管锚点保护，对齐 NestJS assertNotSuperAdminRole）
  Result r = DbUtil::db()->execSqlSync("SELECT role_key FROM sys_role WHERE role_id = ?", roleId);
  return !r.empty() && r[0]["role_key"].as<std::string>() == "admin";
}

void RoleService::assertEditable(const drogon::HttpRequestPtr& req, long roleId) {
  const std::string lang = Env::get().i18nDefaultLang;
  Result r = DbUtil::db()->execSqlSync(
      "SELECT 1 FROM sys_role WHERE role_id = ? AND del_flag = '0'" + DbUtil::tenantAnd("sys_role", req), roleId);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 角色不存在或不属当前租户
  if (isSuperAdminRole(roleId)) throw ApiException(I18n::t("common.forbidden", lang), 500);  // 超管角色受保护
}

std::vector<long> RoleService::findUserIdsByRoleIds(const std::vector<long>& roleIds) {
  if (roleIds.empty()) return {};
  Result r = DbUtil::db()->execSqlSync(
      "SELECT DISTINCT ur.user_id FROM sys_user_role ur WHERE ur.role_id IN (" + DbUtil::joinIds(roleIds) + ")");
  std::vector<long> ids;
  for (const auto& row : r) ids.push_back(row["user_id"].as<long>());
  return ids;
}

void RoleService::addOrUpdate(const drogon::HttpRequestPtr& req, const Json::Value& body,
                              const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long roleId = ji(body, "roleId", 0);
  bool isUpdate = roleId != 0;
  int tenantId = DbUtil::currentTenantId(req);
  if (isUpdate) assertEditable(req, roleId);

  auto menuIds = jarr(body, "menuIds");
  std::string now = DbUtil::utcNow();
  // menu_check_strictly / dept_check_strictly 默认 true（boolean → tinyint 1）
  int menuStrict = body.isMember("menuCheckStrictly") ? (body["menuCheckStrictly"].asBool() ? 1 : 0) : 1;
  int deptStrict = body.isMember("deptCheckStrictly") ? (body["deptCheckStrictly"].asBool() ? 1 : 0) : 1;

  auto db = DbUtil::db();
  if (isUpdate) {
    // 更新：校验 roleKey 在当前租户内(del_flag='0')唯一，排除自身 roleId，重复抛业务异常（对齐 NestJS 编辑分支）
    std::string dupSql = "SELECT 1 FROM sys_role WHERE role_key = " + DbUtil::quote(js(body, "roleKey")) +
                         " AND del_flag = '0' AND role_id != " + std::to_string(roleId) +
                         DbUtil::tenantAnd("sys_role", req) + " LIMIT 1";
    if (!db->execSqlSync(dupSql).empty()) throw ApiException("角色权限字符已存在，请更换", 500);
    db->execSqlSync(
        "UPDATE sys_role SET role_name=?, role_key=?, role_sort=?, status=?, menu_check_strictly=?, "
        "dept_check_strictly=?, remark=?, update_by=?, update_time=? WHERE role_id=?",
        js(body, "roleName"), js(body, "roleKey"), ji(body, "roleSort"), js(body, "status", "0"), menuStrict,
        deptStrict, js(body, "remark"), userName, now, roleId);
  } else {
    // 新增：校验 roleKey 在当前租户内(del_flag='0')唯一，重复抛业务异常（对齐 NestJS findOneBy）
    std::string dupSql = "SELECT 1 FROM sys_role WHERE role_key = " + DbUtil::quote(js(body, "roleKey")) +
                         " AND del_flag = '0'" + DbUtil::tenantAnd("sys_role", req) + " LIMIT 1";
    if (!db->execSqlSync(dupSql).empty()) throw ApiException("角色权限字符已存在，请更换", 500);
    Result r = db->execSqlSync(
        "INSERT INTO sys_role (role_name, role_key, role_sort, data_scope, menu_check_strictly, "
        "dept_check_strictly, status, del_flag, tenant_id, create_by, update_by, create_time, update_time, remark) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, '0', ?, ?, ?, ?, ?, ?)",
        js(body, "roleName"), js(body, "roleKey"), ji(body, "roleSort"), js(body, "dataScope", "1"), menuStrict,
        deptStrict, js(body, "status", "0"), tenantId, userName, userName, now, now, js(body, "remark"));
    roleId = r.insertId();
  }

  // 关联菜单：delete + 批量 insert
  db->execSqlSync("DELETE FROM sys_role_menu WHERE role_id = ?", roleId);
  if (!menuIds.empty()) {
    std::string sql = "INSERT INTO sys_role_menu (role_id, menu_id) VALUES ";
    for (size_t i = 0; i < menuIds.size(); ++i)
      sql += (i ? "," : "") + std::string("(") + std::to_string(roleId) + "," + std::to_string(menuIds[i]) + ")";
    db->execSqlSync(sql);
  }

  // 编辑角色后失效该角色下用户登录态；新增无关联用户
  if (isUpdate) SessionCache::clearUsers(findUserIdsByRoleIds({roleId}));
}

Json::Value RoleService::list(const drogon::HttpRequestPtr& req, const std::string& roleName,
                              const std::string& roleKey, const std::string& status, long skip, long take) {
  std::string where = "del_flag = '0'" + DbUtil::tenantAnd("sys_role", req);
  if (!roleName.empty()) where += " AND role_name LIKE " + DbUtil::quote("%" + roleName + "%");
  if (!roleKey.empty()) where += " AND role_key LIKE " + DbUtil::quote("%" + roleKey + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sys_role WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT role_id, role_name, role_key, role_sort, status, create_time, create_by, remark FROM sys_role WHERE " +
      where + " ORDER BY role_sort ASC, create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["roleId"] = row["role_id"].as<long>();
    o["roleName"] = row["role_name"].as<std::string>();
    o["roleKey"] = row["role_key"].as<std::string>();
    o["roleSort"] = row["role_sort"].as<int>();
    o["status"] = row["status"].as<std::string>();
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

Json::Value RoleService::findById(const drogon::HttpRequestPtr& req, long roleId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT role_id, role_name, role_key, role_sort, data_scope, menu_check_strictly, dept_check_strictly, "
      "status, create_time, create_by, remark FROM sys_role WHERE role_id = ?" + DbUtil::tenantAnd("sys_role", req),
      roleId);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value o(Json::objectValue);
  o["roleId"] = row["role_id"].as<long>();
  o["roleName"] = row["role_name"].as<std::string>();
  o["roleKey"] = row["role_key"].as<std::string>();
  o["roleSort"] = row["role_sort"].as<int>();
  o["dataScope"] = row["data_scope"].isNull() ? "1" : row["data_scope"].as<std::string>();
  o["menuCheckStrictly"] = row["menu_check_strictly"].as<int>() != 0;
  o["deptCheckStrictly"] = row["dept_check_strictly"].as<int>() != 0;
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}

void RoleService::remove(const drogon::HttpRequestPtr& req, const std::vector<long>& roleIds,
                         const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  if (roleIds.empty()) return;
  for (long roleId : roleIds)
    if (isSuperAdminRole(roleId)) throw ApiException(I18n::t("common.forbidden", lang), 500);  // 超管角色受保护
  auto affected = findUserIdsByRoleIds(roleIds);
  DbUtil::db()->execSqlSync(
      "UPDATE sys_role SET del_flag = '2', update_by = " + DbUtil::quote(userName) +
          ", update_time = " + DbUtil::quote(DbUtil::utcNow()) + " WHERE role_id IN (" + DbUtil::joinIds(roleIds) +
          ")" + DbUtil::tenantAnd("sys_role", req));
  SessionCache::clearUsers(affected);
}

void RoleService::updateDataScope(const drogon::HttpRequestPtr& req, const Json::Value& body,
                                  const std::string& userName) {
  long roleId = ji(body, "roleId", 0);
  assertEditable(req, roleId);
  auto deptIds = jarr(body, "deptIds");
  std::string dataScope = js(body, "dataScope", "1");

  auto db = DbUtil::db();
  db->execSqlSync(
      "UPDATE sys_role SET data_scope = ?, update_by = ?, update_time = ? WHERE role_id = ?" +
          DbUtil::tenantAnd("sys_role", req),
      dataScope, userName, DbUtil::utcNow(), roleId);
  db->execSqlSync("DELETE FROM sys_role_dept WHERE role_id = ?", roleId);
  if (!deptIds.empty()) {
    std::string sql = "INSERT INTO sys_role_dept (role_id, dept_id) VALUES ";
    for (size_t i = 0; i < deptIds.size(); ++i)
      sql += (i ? "," : "") + std::string("(") + std::to_string(roleId) + "," + std::to_string(deptIds[i]) + ")";
    db->execSqlSync(sql);
  }
  SessionCache::clearUsers(findUserIdsByRoleIds({roleId}));
}

void RoleService::changeStatus(const drogon::HttpRequestPtr& req, long roleId, const std::string& status,
                               const std::string& userName) {
  assertEditable(req, roleId);
  DbUtil::db()->execSqlSync(
      "UPDATE sys_role SET status = ?, update_by = ?, update_time = ? WHERE role_id = ?" +
          DbUtil::tenantAnd("sys_role", req),
      status, userName, DbUtil::utcNow(), roleId);
  SessionCache::clearUsers(findUserIdsByRoleIds({roleId}));
}

void RoleService::cancel(const drogon::HttpRequestPtr& req, long roleId, const std::vector<long>& userIds) {
  const std::string lang = Env::get().i18nDefaultLang;
  if (isSuperAdminRole(roleId)) throw ApiException(I18n::t("common.forbidden", lang), 500);
  if (!userIds.empty()) {
    DbUtil::db()->execSqlSync("DELETE FROM sys_user_role WHERE role_id = " + std::to_string(roleId) +
                              " AND user_id IN (" + DbUtil::joinIds(userIds) + ")");
  }
  SessionCache::clearUsers(userIds);
}

void RoleService::selectAll(const drogon::HttpRequestPtr& req, long roleId, const std::vector<long>& userIds) {
  const std::string lang = Env::get().i18nDefaultLang;
  if (isSuperAdminRole(roleId)) throw ApiException(I18n::t("common.forbidden", lang), 500);
  if (!userIds.empty()) {
    std::string sql = "INSERT INTO sys_user_role (user_id, role_id) VALUES ";
    for (size_t i = 0; i < userIds.size(); ++i)
      sql += (i ? "," : "") + std::string("(") + std::to_string(userIds[i]) + "," + std::to_string(roleId) + ")";
    DbUtil::db()->execSqlSync(sql);
  }
  SessionCache::clearUsers(userIds);
}
