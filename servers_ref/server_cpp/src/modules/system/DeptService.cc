#include "modules/system/DeptService.h"

#include <drogon/drogon.h>

#include "common/I18nCatalog.h"
#include "common/DbUtil.h"
#include "common/TreeBuilder.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
long ji(const Json::Value& b, const char* k, long def = 0) {
  return b.isMember(k) && !b[k].isNull() ? b[k].asInt64() : def;
}
// 用户串一律走 ? 绑定，不内联（Drogon 全串扫 ? 计数，内联含 ? 的值会与占位符错位）
std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}
}  // namespace

std::optional<DeptService::DeptCore> DeptService::findCoreById(const drogon::HttpRequestPtr& req, long deptId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT mpath, tenant_id FROM sys_dept WHERE dept_id = ?" + DbUtil::tenantAnd("sys_dept", req), deptId);
  if (r.empty()) return std::nullopt;
  return DeptCore{r[0]["mpath"].isNull() ? "" : r[0]["mpath"].as<std::string>(), r[0]["tenant_id"].as<int>()};
}

void DeptService::addOrUpdate(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long parentId = ji(body, "parentId", 0);
  std::string parentMpath;
  if (parentId) {
    auto parent = findCoreById(req, parentId);
    if (!parent) throw ApiException(I18n::t("common.fail", lang), 500);  // 父部门不存在
    parentMpath = parent->mpath;
  }

  long deptId = ji(body, "deptId", 0);
  bool isUpdate = deptId != 0;
  std::string oldMpath;
  int tenantId = DbUtil::currentTenantId(req);
  if (isUpdate) {
    auto exist = findCoreById(req, deptId);
    if (!exist) throw ApiException(I18n::t("common.fail", lang), 500);  // 部门不存在或不属当前租户
    tenantId = exist->tenantId;
    oldMpath = exist->mpath;
    if (parentId && ("." + parentMpath).find("." + std::to_string(deptId) + ".") != std::string::npos) {
      throw ApiException(I18n::t("common.fail", lang), 500);  // 不能挂到自身或子部门下
    }
  }

  std::string now = DbUtil::utcNow();
  std::string parentCol = parentId ? std::to_string(parentId) : "NULL";
  auto db = DbUtil::db();
  // 用户串全部 ? 绑定；可空列用 NULLIF(?, '') 保留 NULL；parent_dept_id/tenant_id 数字内联
  if (isUpdate) {
    db->execSqlSync(
        "UPDATE sys_dept SET dept_name=?, order_num=" + std::to_string(ji(body, "orderNum")) +
            ", leader=NULLIF(?, ''), phone=NULLIF(?, ''), email=NULLIF(?, ''), status=?, parent_dept_id=" + parentCol +
            ", update_by=?, update_time=? WHERE dept_id=" + std::to_string(deptId),
        js(body, "deptName"), js(body, "leader"), js(body, "phone"), js(body, "email"), js(body, "status", "0"),
        userName, now);
  } else {
    Result r = db->execSqlSync(
        "INSERT INTO sys_dept (dept_name, order_num, leader, phone, email, status, del_flag, parent_dept_id, "
        "mpath, tenant_id, create_by, update_by, create_time, update_time, remark) VALUES (?, " +
            std::to_string(ji(body, "orderNum")) + ", NULLIF(?, ''), NULLIF(?, ''), NULLIF(?, ''), ?, '0', " +
            parentCol + ", '', " + std::to_string(tenantId) + ", ?, ?, ?, ?, '')",
        js(body, "deptName"), js(body, "leader"), js(body, "phone"), js(body, "email"), js(body, "status", "0"),
        userName, userName, now, now);
    deptId = r.insertId();
  }

  std::string newMpath = parentMpath + std::to_string(deptId) + ".";
  if (oldMpath != newMpath || !isUpdate) {
    db->execSqlSync("UPDATE sys_dept SET mpath = ? WHERE dept_id = ?", newMpath, deptId);
  }
  if (isUpdate && !oldMpath.empty() && oldMpath != newMpath) {
    db->execSqlSync("UPDATE sys_dept SET mpath = REPLACE(mpath, ?, ?) WHERE mpath LIKE ? AND dept_id != ?", oldMpath,
                    newMpath, oldMpath + "%", deptId);
  }
}

Json::Value DeptService::list(const drogon::HttpRequestPtr& req, const std::string& deptName,
                              const std::string& status) {
  std::string sql =
      "SELECT dept_id, create_time, dept_name, order_num, status, IFNULL(parent_dept_id,0) AS parent_id "
      "FROM sys_dept WHERE del_flag = '0'";
  if (!deptName.empty()) sql += " AND dept_name LIKE " + DbUtil::quote("%" + deptName + "%");
  if (!status.empty()) sql += " AND status = " + DbUtil::quote(status);
  sql += DbUtil::tenantAnd("sys_dept", req) + " ORDER BY order_num ASC, create_time ASC";
  Result r = DbUtil::db()->execSqlSync(sql);
  Json::Value arr(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value d(Json::objectValue);
    d["deptId"] = row["dept_id"].as<long>();
    d["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    d["deptName"] = row["dept_name"].as<std::string>();
    d["orderNum"] = row["order_num"].as<int>();
    d["status"] = row["status"].as<std::string>();
    d["parentId"] = row["parent_id"].as<long>();
    arr.append(d);
  }
  return arr;
}

Json::Value DeptService::findRawById(const drogon::HttpRequestPtr& req, long deptId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT dept_id, create_time, dept_name, order_num, status, leader, phone, email, "
      "IFNULL(parent_dept_id,0) AS parent_id FROM sys_dept WHERE del_flag = '0' AND dept_id = ?" +
          DbUtil::tenantAnd("sys_dept", req),
      deptId);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value d(Json::objectValue);
  d["deptId"] = row["dept_id"].as<long>();
  d["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  d["deptName"] = row["dept_name"].as<std::string>();
  d["orderNum"] = row["order_num"].as<int>();
  d["status"] = row["status"].as<std::string>();
  d["leader"] = row["leader"].isNull() ? "" : row["leader"].as<std::string>();
  d["phone"] = row["phone"].isNull() ? "" : row["phone"].as<std::string>();
  d["email"] = row["email"].isNull() ? "" : row["email"].as<std::string>();
  d["parentId"] = row["parent_id"].as<long>();
  return d;
}

Json::Value DeptService::outList(const drogon::HttpRequestPtr& req, long deptId) {
  std::string like = "%." + std::to_string(deptId) + ".%";
  Result r = DbUtil::db()->execSqlSync(
      "SELECT dept_id, create_time, dept_name, order_num, status, IFNULL(parent_dept_id,0) AS parent_id "
      "FROM sys_dept WHERE del_flag = '0' AND concat('.', mpath) NOT LIKE ?" + DbUtil::tenantAnd("sys_dept", req),
      like);
  Json::Value arr(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value d(Json::objectValue);
    d["deptId"] = row["dept_id"].as<long>();
    d["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    d["deptName"] = row["dept_name"].as<std::string>();
    d["orderNum"] = row["order_num"].as<int>();
    d["status"] = row["status"].as<std::string>();
    d["parentId"] = row["parent_id"].as<long>();
    arr.append(d);
  }
  return arr;
}

Json::Value DeptService::treeselectByOrg(const drogon::HttpRequestPtr& req, const std::string& dataScopeSql) {
  // inner join user on dept.create_by = user.user_name（对齐 NestJS treeselectByOrg）
  std::string sql =
      "SELECT dept.dept_id AS id, dept.dept_name AS label, IFNULL(dept.parent_dept_id,0) AS parent_id "
      "FROM sys_dept dept INNER JOIN sys_user user ON dept.create_by = user.user_name WHERE dept.del_flag = '0'";
  sql += DbUtil::tenantAnd("dept", req);
  if (!dataScopeSql.empty()) sql += " AND " + dataScopeSql;
  Result r = DbUtil::db()->execSqlSync(sql);
  std::vector<TreeBuilder::Node> nodes;
  for (const auto& row : r)
    nodes.push_back({row["id"].as<long>(), row["label"].as<std::string>(), row["parent_id"].as<long>()});
  return TreeBuilder::build(nodes);
}

Json::Value DeptService::treeselect(const drogon::HttpRequestPtr& req) {
  std::string sql =
      "SELECT dept_id AS id, dept_name AS label, IFNULL(parent_dept_id,0) AS parent_id FROM sys_dept "
      "WHERE del_flag = '0'" +
      DbUtil::tenantAnd("sys_dept", req);
  Result r = DbUtil::db()->execSqlSync(sql);
  std::vector<TreeBuilder::Node> nodes;
  for (const auto& row : r)
    nodes.push_back({row["id"].as<long>(), row["label"].as<std::string>(), row["parent_id"].as<long>()});
  return TreeBuilder::build(nodes);
}

std::vector<long> DeptService::getCheckedKeys(const drogon::HttpRequestPtr& req, long roleId) {
  std::string sql =
      "SELECT dept.dept_id AS dept_id FROM sys_dept dept "
      "INNER JOIN sys_role_dept rd ON rd.dept_id = dept.dept_id "
      "INNER JOIN sys_role role ON role.role_id = rd.role_id AND role.del_flag = '0' "
      "WHERE rd.role_id = ? AND dept.del_flag = '0'" +
      DbUtil::tenantAnd("dept", req);
  Result r = DbUtil::db()->execSqlSync(sql, roleId);
  std::vector<long> ids;
  for (const auto& row : r) ids.push_back(row["dept_id"].as<long>());
  return ids;
}

bool DeptService::hasChildren(const drogon::HttpRequestPtr& req, long parentId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT 1 FROM sys_dept WHERE del_flag = '0' AND parent_dept_id = ?" + DbUtil::tenantAnd("sys_dept", req) +
          " LIMIT 1",
      parentId);
  return !r.empty();
}

void DeptService::remove(const drogon::HttpRequestPtr& req, long deptId, const std::string& userName) {
  DbUtil::db()->execSqlSync(
      "UPDATE sys_dept SET del_flag = '2', update_by = ?, update_time = ? WHERE dept_id = ?" +
          DbUtil::tenantAnd("sys_dept", req),
      userName, DbUtil::utcNow(), deptId);
}
