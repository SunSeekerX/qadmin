#include "modules/infra/ApiLogService.h"

#include <drogon/drogon.h>

#include "common/I18nCatalog.h"
#include "common/TimeUtil.h"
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
std::string strVal(const Row& row, const char* col) { return row[col].isNull() ? "" : row[col].as<std::string>(); }

Json::Value accessRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["userId"] = row["user_id"].as<long>();
  o["requestMethod"] = strVal(row, "request_method");
  o["requestUrl"] = strVal(row, "request_url");
  o["requestParams"] = strVal(row, "request_params");
  o["userIp"] = strVal(row, "user_ip");
  o["userAgent"] = strVal(row, "user_agent");
  o["status"] = row["status"].as<int>();
  o["resultCode"] = row["result_code"].as<int>();
  o["resultMsg"] = strVal(row, "result_msg");
  o["duration"] = row["duration"].as<int>();
  o["createTime"] = strVal(row, "create_time");
  return o;
}

Json::Value errorRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["userId"] = row["user_id"].as<long>();
  o["requestMethod"] = strVal(row, "request_method");
  o["requestUrl"] = strVal(row, "request_url");
  o["requestParams"] = strVal(row, "request_params");
  o["userIp"] = strVal(row, "user_ip");
  o["userAgent"] = strVal(row, "user_agent");
  o["exceptionName"] = strVal(row, "exception_name");
  o["exceptionMessage"] = strVal(row, "exception_message");
  o["exceptionStackTrace"] = strVal(row, "exception_stack_trace");
  o["processStatus"] = strVal(row, "process_status");
  o["createTime"] = strVal(row, "create_time");
  return o;
}
}  // namespace

ApiLogService& ApiLogService::instance() {
  static ApiLogService inst;
  return inst;
}

void ApiLogService::addAccessLog(const Json::Value& row) {
  // 热路径 fire-and-forget：execSqlAsync 不阻塞事件循环，失败仅打印（对齐 NestJS .catch(console.error)）
  DbUtil::db()->execSqlAsync(
      "INSERT INTO api_access_log (user_id, request_method, request_url, request_params, user_ip, user_agent, "
      "status, result_code, result_msg, duration, create_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
      [](const Result&) {},
      [](const drogon::orm::DrogonDbException& e) { std::cerr << "[apiLog.addAccessLog] " << e.base().what() << '\n'; },
      ji(row, "userId"), js(row, "requestMethod"), js(row, "requestUrl"), js(row, "requestParams"), js(row, "userIp"),
      js(row, "userAgent"), ji(row, "status"), ji(row, "resultCode"), js(row, "resultMsg"), ji(row, "duration"),
      js(row, "createTime"));
}

void ApiLogService::addErrorLog(const Json::Value& row) {
  DbUtil::db()->execSqlAsync(
      "INSERT INTO api_error_log (user_id, request_method, request_url, request_params, user_ip, user_agent, "
      "exception_name, exception_message, exception_stack_trace, process_status, create_time) "
      "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
      [](const Result&) {},
      [](const drogon::orm::DrogonDbException& e) { std::cerr << "[apiLog.addErrorLog] " << e.base().what() << '\n'; },
      ji(row, "userId"), js(row, "requestMethod"), js(row, "requestUrl"), js(row, "requestParams"), js(row, "userIp"),
      js(row, "userAgent"), js(row, "exceptionName"), js(row, "exceptionMessage"), js(row, "exceptionStackTrace"),
      js(row, "processStatus", "0"), js(row, "createTime"));
}

Json::Value ApiLogService::accessList(const std::string& requestUrl, long userId, const std::string& beginTime,
                                      const std::string& endTime, long skip, long take) {
  std::string where = "1=1";
  if (!requestUrl.empty()) where += " AND request_url LIKE " + DbUtil::quote("%" + requestUrl + "%");
  // userId 仅在 truthy 时过滤（userId=0 不过滤，对齐 NestJS falsy 守卫）
  if (userId != 0) where += " AND user_id = " + std::to_string(userId);
  // 业务时区日期范围（>= begin、<= end 闭区间，对齐 NestJS bizDateRangeWhere / LogService appendDateRange）
  std::string lo, hi;
  if (!beginTime.empty() && TimeUtil::bizBeginToUtc(beginTime, lo)) where += " AND create_time >= " + DbUtil::quote(lo);
  if (!endTime.empty() && TimeUtil::bizEndInclusiveToUtc(endTime, hi)) where += " AND create_time <= " + DbUtil::quote(hi);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM api_access_log WHERE " + where);
  long total = cnt[0]["total"].as<long>();
  Json::Value rows(Json::arrayValue);
  if (take > 0) {
    std::string sql = "SELECT * FROM api_access_log WHERE " + where + " ORDER BY id DESC LIMIT " +
                      std::to_string(skip) + ", " + std::to_string(take);
    Result r = db->execSqlSync(sql);
    for (const auto& row : r) rows.append(accessRow(row));
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

Json::Value ApiLogService::errorList(const std::string& requestUrl, const std::string& processStatus, long skip,
                                     long take) {
  std::string where = "1=1";
  if (!requestUrl.empty()) where += " AND request_url LIKE " + DbUtil::quote("%" + requestUrl + "%");
  if (!processStatus.empty()) where += " AND process_status = " + DbUtil::quote(processStatus);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM api_error_log WHERE " + where);
  long total = cnt[0]["total"].as<long>();
  Json::Value rows(Json::arrayValue);
  if (take > 0) {
    std::string sql = "SELECT * FROM api_error_log WHERE " + where + " ORDER BY id DESC LIMIT " +
                      std::to_string(skip) + ", " + std::to_string(take);
    Result r = db->execSqlSync(sql);
    for (const auto& row : r) rows.append(errorRow(row));
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

void ApiLogService::updateErrorProcess(long id, const std::string& processStatus) {
  Result r = DbUtil::db()->execSqlSync("SELECT id FROM api_error_log WHERE id = ?", id);
  if (r.empty()) throw ApiException("错误日志不存在", 500);
  DbUtil::db()->execSqlSync("UPDATE api_error_log SET process_status = ? WHERE id = ?", processStatus, id);
}

void ApiLogService::cleanAccess() { DbUtil::db()->execSqlSync("DELETE FROM api_access_log"); }

long ApiLogService::cleanAccessBefore(const std::string& cutoffUtc) { return deleteBefore("api_access_log", cutoffUtc); }

long ApiLogService::cleanErrorBefore(const std::string& cutoffUtc) { return deleteBefore("api_error_log", cutoffUtc); }

long ApiLogService::deleteBefore(const std::string& table, const std::string& cutoffUtc) {
  long total = 0;
  auto db = DbUtil::db();
  for (;;) {
    Result r = db->execSqlSync("DELETE FROM " + table + " WHERE create_time < " + DbUtil::quote(cutoffUtc) + " LIMIT 1000");
    long affected = static_cast<long>(r.affectedRows());
    total += affected;
    if (affected < 1000) break;
  }
  return total;
}
