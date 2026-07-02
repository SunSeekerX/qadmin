#include "modules/system/MenuService.h"

#include <drogon/drogon.h>

#include "common/I18nCatalog.h"
#include "common/DbUtil.h"
#include "modules/login/SessionCache.h"
#include "common/TreeBuilder.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {

// JSON 取整数（缺失/null 返回默认）
long ji(const Json::Value& b, const char* k, long def = 0) {
  return b.isMember(k) && !b[k].isNull() ? b[k].asInt64() : def;
}
// JSON 取字符串（缺失/null 返回默认）；用户串一律走 ? 绑定，不内联（Drogon 全串扫 ? 计数，内联含 ? 的值会错位）
std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}

}  // namespace

std::optional<std::string> MenuService::findMpathById(long menuId) {
  Result r = DbUtil::db()->execSqlSync("SELECT mpath FROM sys_menu WHERE menu_id = ?", menuId);
  if (r.empty()) return std::nullopt;
  return r[0]["mpath"].isNull() ? "" : r[0]["mpath"].as<std::string>();
}

std::vector<long> MenuService::findUserIdsByMenuId(long menuId) {
  // 含子树：菜单本身 + 所有后代（对齐 NestJS findUserIdsByMenuId，父菜单变化影响后代可见性）
  std::string like = "%." + std::to_string(menuId) + ".%";
  Result r = DbUtil::db()->execSqlSync(
      "SELECT DISTINCT ur.user_id FROM sys_menu m "
      "JOIN sys_role_menu rm ON rm.menu_id = m.menu_id "
      "JOIN sys_user_role ur ON ur.role_id = rm.role_id "
      "WHERE m.menu_id = ? OR concat('.', m.mpath) LIKE ?",
      menuId, like);
  std::vector<long> ids;
  for (const auto& row : r) ids.push_back(row["user_id"].as<long>());
  return ids;
}

void MenuService::addOrUpdate(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long parentId = ji(body, "parentId", 0);
  std::string parentMpath;
  if (parentId) {
    auto mp = findMpathById(parentId);
    if (!mp) throw ApiException(I18n::t("common.fail", lang), 500);  // 父菜单不存在
    parentMpath = *mp;
  }

  long menuId = ji(body, "menuId", 0);
  bool isUpdate = menuId != 0;
  std::string oldMpath;
  if (isUpdate) {
    auto existing = findMpathById(menuId);
    oldMpath = existing ? *existing : "";
    // 禁止挂到自己或子孙下
    if (parentId && ("." + parentMpath).find("." + std::to_string(menuId) + ".") != std::string::npos) {
      throw ApiException(I18n::t("common.fail", lang), 500);
    }
  }

  std::string now = DbUtil::utcNow();
  std::string parentCol = parentId ? std::to_string(parentId) : "NULL";

  auto db = DbUtil::db();
  // 用户串全部 ? 绑定；可空列用 NULLIF(?, '') 保留 NULL 语义；parent_menu_id/数字内联
  if (isUpdate) {
    db->execSqlSync(
        "UPDATE sys_menu SET menu_name=?, order_num=" + std::to_string(ji(body, "orderNum")) +
            ", path=?, component=NULLIF(?, ''), query=NULLIF(?, ''), is_frame=" +
            std::to_string(ji(body, "isFrame", 1)) + ", is_cache=?, menu_type=?, visible=?, status=?, "
            "perms=NULLIF(?, ''), icon=?, parent_menu_id=" + parentCol +
            ", update_by=?, update_time=? WHERE menu_id=" + std::to_string(menuId),
        js(body, "menuName"), js(body, "path"), js(body, "component"), js(body, "query"), js(body, "isCache", "0"),
        js(body, "menuType"), js(body, "visible", "0"), js(body, "status", "0"), js(body, "perms"),
        js(body, "icon", "#"), userName, now);
  } else {
    Result r = db->execSqlSync(
        "INSERT INTO sys_menu (menu_name, order_num, path, component, query, is_frame, is_cache, menu_type, "
        "visible, status, perms, icon, parent_menu_id, mpath, create_by, update_by, create_time, update_time, "
        "remark) VALUES (?, " +
            std::to_string(ji(body, "orderNum")) + ", ?, NULLIF(?, ''), NULLIF(?, ''), " +
            std::to_string(ji(body, "isFrame", 1)) + ", ?, ?, ?, ?, NULLIF(?, ''), ?, " + parentCol +
            ", '', ?, ?, ?, ?, '')",
        js(body, "menuName"), js(body, "path"), js(body, "component"), js(body, "query"), js(body, "isCache", "0"),
        js(body, "menuType"), js(body, "visible", "0"), js(body, "status", "0"), js(body, "perms"),
        js(body, "icon", "#"), userName, userName, now, now);
    menuId = r.insertId();
  }

  // mpath = 父 mpath + 自身 id + '.'
  std::string newMpath = parentMpath + std::to_string(menuId) + ".";
  if (oldMpath != newMpath || !isUpdate) {
    db->execSqlSync("UPDATE sys_menu SET mpath = ? WHERE menu_id = ?", newMpath, menuId);
  }
  // 改父级时刷新所有子孙 mpath 前缀
  if (isUpdate && !oldMpath.empty() && oldMpath != newMpath) {
    db->execSqlSync("UPDATE sys_menu SET mpath = REPLACE(mpath, ?, ?) WHERE mpath LIKE ? AND menu_id != ?",
                    oldMpath, newMpath, oldMpath + "%", menuId);
  }

  // 编辑菜单影响已分配该菜单的角色，失效相关用户登录态；新增无关联角色
  if (isUpdate) SessionCache::clearUsers(findUserIdsByMenuId(menuId));
}

Json::Value MenuService::list(const std::string& menuName, const std::string& status) {
  std::string sql =
      "SELECT menu_id, create_time, menu_name, order_num, status, perms, icon, component, menu_type, "
      "IFNULL(parent_menu_id,0) AS parent_id FROM sys_menu WHERE 1=1";
  if (!menuName.empty()) sql += " AND menu_name LIKE " + DbUtil::quote("%" + menuName + "%");
  if (!status.empty()) sql += " AND status = " + DbUtil::quote(status);
  sql += " ORDER BY order_num ASC, create_time ASC";
  Result r = DbUtil::db()->execSqlSync(sql);
  Json::Value arr(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value m(Json::objectValue);
    m["menuId"] = row["menu_id"].as<long>();
    m["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    m["menuName"] = row["menu_name"].as<std::string>();
    m["orderNum"] = row["order_num"].as<int>();
    m["status"] = row["status"].isNull() ? "" : row["status"].as<std::string>();
    m["perms"] = row["perms"].isNull() ? "" : row["perms"].as<std::string>();
    m["icon"] = row["icon"].isNull() ? "" : row["icon"].as<std::string>();
    m["component"] = row["component"].isNull() ? "" : row["component"].as<std::string>();
    m["menuType"] = row["menu_type"].as<std::string>();
    m["parentId"] = row["parent_id"].as<long>();
    arr.append(m);
  }
  return arr;
}

Json::Value MenuService::findRawById(long menuId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT menu_id, create_time, menu_name, order_num, status, perms, icon, component, menu_type, "
      "is_frame, is_cache, visible, path, query, IFNULL(parent_menu_id,0) AS parent_id "
      "FROM sys_menu WHERE menu_id = ?",
      menuId);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value m(Json::objectValue);
  m["menuId"] = row["menu_id"].as<long>();
  m["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  m["menuName"] = row["menu_name"].as<std::string>();
  m["orderNum"] = row["order_num"].as<int>();
  m["status"] = row["status"].isNull() ? "" : row["status"].as<std::string>();
  m["perms"] = row["perms"].isNull() ? "" : row["perms"].as<std::string>();
  m["icon"] = row["icon"].isNull() ? "" : row["icon"].as<std::string>();
  m["component"] = row["component"].isNull() ? "" : row["component"].as<std::string>();
  m["menuType"] = row["menu_type"].as<std::string>();
  m["isFrame"] = row["is_frame"].as<int>();
  m["isCache"] = row["is_cache"].isNull() ? "" : row["is_cache"].as<std::string>();
  m["visible"] = row["visible"].isNull() ? "" : row["visible"].as<std::string>();
  m["path"] = row["path"].isNull() ? "" : row["path"].as<std::string>();
  m["query"] = row["query"].isNull() ? "" : row["query"].as<std::string>();
  m["parentId"] = row["parent_id"].as<long>();
  return m;
}

Json::Value MenuService::outList(long menuId) {
  std::string like = "%." + std::to_string(menuId) + ".%";
  Result r = DbUtil::db()->execSqlSync(
      "SELECT menu_id, create_time, menu_name, order_num, status, perms, icon, component, menu_type, "
      "IFNULL(parent_menu_id,0) AS parent_id FROM sys_menu WHERE concat('.', mpath) NOT LIKE ?",
      like);
  Json::Value arr(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value m(Json::objectValue);
    m["menuId"] = row["menu_id"].as<long>();
    m["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    m["menuName"] = row["menu_name"].as<std::string>();
    m["orderNum"] = row["order_num"].as<int>();
    m["status"] = row["status"].isNull() ? "" : row["status"].as<std::string>();
    m["perms"] = row["perms"].isNull() ? "" : row["perms"].as<std::string>();
    m["icon"] = row["icon"].isNull() ? "" : row["icon"].as<std::string>();
    m["component"] = row["component"].isNull() ? "" : row["component"].as<std::string>();
    m["menuType"] = row["menu_type"].as<std::string>();
    m["parentId"] = row["parent_id"].as<long>();
    arr.append(m);
  }
  return arr;
}

Json::Value MenuService::treeselect() {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT menu_id, menu_name, IFNULL(parent_menu_id,0) AS parent_id FROM sys_menu ORDER BY order_num ASC");
  std::vector<TreeBuilder::Node> nodes;
  for (const auto& row : r)
    nodes.push_back({row["menu_id"].as<long>(), row["menu_name"].as<std::string>(), row["parent_id"].as<long>()});
  return TreeBuilder::build(nodes);
}

std::vector<long> MenuService::getCheckedKeys(long roleId) {
  // join 出菜单 + 角色的 menu_check_strictly（父子联动标记取自角色行，对齐 NestJS）
  Result r = DbUtil::db()->execSqlSync(
      "SELECT m.menu_id, m.mpath, r.menu_check_strictly FROM sys_menu m "
      "INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id "
      "INNER JOIN sys_role r ON r.role_id = rm.role_id "
      "WHERE rm.role_id = ? AND r.del_flag = '0'",
      roleId);
  struct MenuRow {
    long menuId;
    std::string mpath;
  };
  std::vector<MenuRow> rows;
  bool menuCheckStrictly = false;
  bool first = true;
  for (const auto& row : r) {
    rows.push_back({row["menu_id"].as<long>(), row["mpath"].isNull() ? "" : row["mpath"].as<std::string>()});
    if (first) {
      menuCheckStrictly = row["menu_check_strictly"].as<int>() != 0;
      first = false;
    }
  }
  std::vector<long> result;
  for (const auto& row : rows) {
    if (menuCheckStrictly) {
      // 父子联动：排除「是其它选中项祖先」的节点（只留叶子）
      bool isAncestor = false;
      for (const auto& other : rows) {
        if (other.menuId != row.menuId &&
            ("." + other.mpath).find("." + std::to_string(row.menuId) + ".") != std::string::npos) {
          isAncestor = true;
          break;
        }
      }
      if (isAncestor) continue;
    }
    result.push_back(row.menuId);
  }
  return result;
}

bool MenuService::hasChildren(long menuId) {
  Result r = DbUtil::db()->execSqlSync("SELECT 1 FROM sys_menu WHERE parent_menu_id = ? LIMIT 1", menuId);
  return !r.empty();
}

void MenuService::remove(long menuId) {
  auto db = DbUtil::db();
  Result exist = db->execSqlSync("SELECT 1 FROM sys_menu WHERE menu_id = ?", menuId);
  if (exist.empty()) return;
  // 删除前取受影响用户，删除后失效其登录态
  auto affected = findUserIdsByMenuId(menuId);
  db->execSqlSync("DELETE FROM sys_role_menu WHERE menu_id = ?", menuId);
  db->execSqlSync("DELETE FROM sys_menu WHERE menu_id = ?", menuId);
  SessionCache::clearUsers(affected);
}
