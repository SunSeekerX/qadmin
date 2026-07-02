#include "modules/system/NoticeService.h"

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
}  // namespace

void NoticeService::addOrUpdate(const drogon::HttpRequestPtr& req, const Json::Value& body,
                                const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long noticeId = ji(body, "noticeId", 0);
  bool isUpdate = noticeId != 0;
  int tenantId = DbUtil::currentTenantId(req);
  if (isUpdate) {
    Result r = DbUtil::db()->execSqlSync(
        "SELECT notice_id FROM sys_notice WHERE notice_id = ?" + DbUtil::tenantAnd("sys_notice", req), noticeId);
    if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 公告不存在或不属于当前租户
  }

  std::string now = DbUtil::utcNow();
  auto db = DbUtil::db();
  if (isUpdate) {
    db->execSqlSync(
        "UPDATE sys_notice SET notice_title=?, notice_type=?, notice_content=?, status=?, remark=?, update_by=?, "
        "update_time=? WHERE notice_id=?",
        js(body, "noticeTitle"), js(body, "noticeType"), js(body, "noticeContent"), js(body, "status", "0"),
        js(body, "remark"), userName, now, noticeId);
  } else {
    db->execSqlSync(
        "INSERT INTO sys_notice (notice_title, notice_type, notice_content, status, remark, tenant_id, create_by, "
        "update_by, create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        js(body, "noticeTitle"), js(body, "noticeType"), js(body, "noticeContent"), js(body, "status", "0"),
        js(body, "remark"), tenantId, userName, userName, now, now);
  }
}

Json::Value NoticeService::list(const drogon::HttpRequestPtr& req, const std::string& noticeTitle,
                                const std::string& createBy, const std::string& noticeType, long skip, long take) {
  std::string where = "1=1" + DbUtil::tenantAnd("sys_notice", req);
  if (!noticeTitle.empty()) where += " AND notice_title LIKE " + DbUtil::quote("%" + noticeTitle + "%");
  if (!createBy.empty()) where += " AND create_by LIKE " + DbUtil::quote("%" + createBy + "%");
  if (!noticeType.empty()) where += " AND notice_type = " + DbUtil::quote(noticeType);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sys_notice WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT notice_id, notice_title, notice_type, status, create_time, create_by FROM sys_notice WHERE " + where +
      " ORDER BY create_time DESC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["noticeId"] = row["notice_id"].as<long>();
    o["noticeTitle"] = row["notice_title"].as<std::string>();
    o["noticeType"] = row["notice_type"].as<std::string>();
    o["status"] = row["status"].as<std::string>();
    o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    o["createBy"] = row["create_by"].as<std::string>();
    rows.append(o);
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value NoticeService::findById(const drogon::HttpRequestPtr& req, long noticeId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT notice_id, notice_title, notice_type, notice_content, status, create_time, create_by, remark "
      "FROM sys_notice WHERE notice_id = ?" +
          DbUtil::tenantAnd("sys_notice", req),
      noticeId);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value o(Json::objectValue);
  o["noticeId"] = row["notice_id"].as<long>();
  o["noticeTitle"] = row["notice_title"].as<std::string>();
  o["noticeType"] = row["notice_type"].as<std::string>();
  o["noticeContent"] = row["notice_content"].isNull() ? "" : row["notice_content"].as<std::string>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}

void NoticeService::remove(const drogon::HttpRequestPtr& req, const std::vector<long>& noticeIds) {
  if (noticeIds.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM sys_notice WHERE notice_id IN (" + DbUtil::joinIds(noticeIds) + ")" +
                            DbUtil::tenantAnd("sys_notice", req));
}
