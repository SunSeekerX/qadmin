#include "modules/system/PostService.h"

#include <drogon/drogon.h>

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

Json::Value postRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["postId"] = row["post_id"].as<long>();
  o["postCode"] = row["post_code"].as<std::string>();
  o["postName"] = row["post_name"].as<std::string>();
  o["postSort"] = row["post_sort"].as<int>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}
}  // namespace

bool PostService::existsByPostCode(const drogon::HttpRequestPtr& req, const std::string& postCode) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT post_id FROM sys_post WHERE post_code = " + DbUtil::quote(postCode) + DbUtil::tenantAnd("sys_post", req));
  return !r.empty();
}

void PostService::addOrUpdate(const drogon::HttpRequestPtr& req, const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long postId = ji(body, "postId", 0);
  bool isUpdate = postId != 0;
  int tenantId = DbUtil::currentTenantId(req);
  if (isUpdate) {
    // 编辑前校验属于当前租户
    Result r = DbUtil::db()->execSqlSync(
        "SELECT post_id FROM sys_post WHERE post_id = ?" + DbUtil::tenantAnd("sys_post", req), postId);
    if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 岗位不存在或不属于当前租户
  }

  std::string now = DbUtil::utcNow();
  auto db = DbUtil::db();
  if (isUpdate) {
    db->execSqlSync(
        "UPDATE sys_post SET post_code=?, post_name=?, post_sort=?, status=?, remark=?, update_by=?, update_time=? "
        "WHERE post_id=?",
        js(body, "postCode"), js(body, "postName"), ji(body, "postSort"), js(body, "status", "0"), js(body, "remark"),
        userName, now, postId);
  } else {
    db->execSqlSync(
        "INSERT INTO sys_post (post_code, post_name, post_sort, status, remark, tenant_id, create_by, update_by, "
        "create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        js(body, "postCode"), js(body, "postName"), ji(body, "postSort"), js(body, "status", "0"), js(body, "remark"),
        tenantId, userName, userName, now, now);
  }
}

Json::Value PostService::list(const drogon::HttpRequestPtr& req, const std::string& postCode,
                              const std::string& postName, const std::string& status, long skip, long take) {
  std::string where = "1=1" + DbUtil::tenantAnd("sys_post", req);
  if (!postCode.empty()) where += " AND post_code LIKE " + DbUtil::quote("%" + postCode + "%");
  if (!postName.empty()) where += " AND post_name LIKE " + DbUtil::quote("%" + postName + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sys_post WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT post_id, post_code, post_name, post_sort, status, create_time, create_by, remark FROM sys_post WHERE " +
      where + " ORDER BY post_sort ASC, create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(postRow(row));
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value PostService::findById(const drogon::HttpRequestPtr& req, long postId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT post_id, post_code, post_name, post_sort, status, create_time, create_by, remark FROM sys_post "
      "WHERE post_id = ?" +
          DbUtil::tenantAnd("sys_post", req),
      postId);
  if (r.empty()) return Json::Value(Json::nullValue);
  return postRow(r[0]);
}

void PostService::remove(const drogon::HttpRequestPtr& req, const std::vector<long>& postIds) {
  if (postIds.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM sys_post WHERE post_id IN (" + DbUtil::joinIds(postIds) + ")" +
                            DbUtil::tenantAnd("sys_post", req));
}
