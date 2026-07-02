#include "modules_biz/isay/IsayService.h"

#include <drogon/drogon.h>

#include "common/DbUtil.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}

// 完整行 → JSON
Json::Value rowToJson(const Row& row) {
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["content"] = row["content"].as<std::string>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["updateTime"] = row["update_time"].isNull() ? "" : row["update_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["updateBy"] = row["update_by"].as<std::string>();
  o["remark"] = row["remark"].as<std::string>();
  return o;
}
}  // namespace

void IsayService::add(const Json::Value& body, const std::string& userName) {
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO biz_isay (content, status, create_by, update_by, create_time, update_time) "
      "VALUES (?, ?, ?, ?, ?, ?)",
      js(body, "content"), js(body, "status", "0"), userName, userName, now, now);
}

void IsayService::update(const Json::Value& body, const std::string& userName) {
  long id = body.isMember("id") && !body["id"].isNull() ? body["id"].asInt64() : 0;
  DbUtil::db()->execSqlSync("UPDATE biz_isay SET content=?, status=?, update_by=?, update_time=? WHERE id=?",
                            js(body, "content"), js(body, "status", "0"), userName, DbUtil::utcNow(), id);
}

Json::Value IsayService::list(const std::string& status, const std::string& keyword, long skip, long take) {
  std::string where = "1=1";
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);
  if (!keyword.empty()) where += " AND content LIKE " + DbUtil::quote("%" + keyword + "%");

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM biz_isay WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, content, status, create_time, update_time, create_by, update_by, remark FROM biz_isay WHERE " +
      where + " ORDER BY create_time DESC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(rowToJson(row));
  Json::Value out(Json::objectValue);
  out["rows"] = rows;
  out["total"] = static_cast<Json::Int64>(total);
  return out;
}

Json::Value IsayService::publicList(const std::string& keyword, long skip, long take) {
  std::string where = "status = '0'";
  if (!keyword.empty()) where += " AND content LIKE " + DbUtil::quote("%" + keyword + "%");

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM biz_isay WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql = "SELECT id, content, create_time FROM biz_isay WHERE " + where + " ORDER BY create_time DESC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["content"] = row["content"].as<std::string>();
    o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    rows.append(o);
  }
  Json::Value out(Json::objectValue);
  out["rows"] = rows;
  out["total"] = static_cast<Json::Int64>(total);
  return out;
}

Json::Value IsayService::findById(long id) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, content, status, create_time, update_time, create_by, update_by, remark FROM biz_isay WHERE id = ?",
      id);
  if (r.empty()) return Json::Value(Json::nullValue);
  return rowToJson(r[0]);
}

void IsayService::remove(const std::vector<long>& ids) {
  if (ids.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM biz_isay WHERE id IN (" + DbUtil::joinIds(ids) + ")");
}
