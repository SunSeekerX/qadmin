#include "modules/monitor/LogService.h"

#include <drogon/drogon.h>

#include <iostream>
#include <regex>

#include "common/I18nCatalog.h"
#include "common/TimeUtil.h"
#include "common/DbUtil.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
// orderByColumn 白名单校验（防注入，对齐 NestJS 后端排序仅拼列名）：字母开头 + 字母数字下划线
bool validCol(const std::string& col) {
  static const std::regex pattern("^[a-zA-Z][a-zA-Z0-9_]*$");
  return std::regex_match(col, pattern);
}

// 拼业务时区日期范围条件（>= begin、<= end，闭区间，对齐 NestJS bizDateRangeWhere）
void appendDateRange(std::string& where, const std::string& column, const std::string& beginTime,
                     const std::string& endTime) {
  std::string lo, hi;
  if (!beginTime.empty() && TimeUtil::bizBeginToUtc(beginTime, lo)) where += " AND " + column + " >= " + DbUtil::quote(lo);
  if (!endTime.empty() && TimeUtil::bizEndInclusiveToUtc(endTime, hi)) where += " AND " + column + " <= " + DbUtil::quote(hi);
}

std::string strVal(const Row& row, const char* col) {
  return row[col].isNull() ? "" : row[col].as<std::string>();
}

Json::Value operLogRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["operId"] = row["oper_id"].as<long>();
  o["title"] = strVal(row, "title");
  o["businessType"] = strVal(row, "business_type");
  o["method"] = strVal(row, "method");
  o["requestMethod"] = strVal(row, "request_method");
  o["operatorType"] = strVal(row, "operator_type");
  o["operName"] = strVal(row, "oper_name");
  o["deptName"] = strVal(row, "dept_name");
  o["operUrl"] = strVal(row, "oper_url");
  o["operIp"] = strVal(row, "oper_ip");
  o["operLocation"] = strVal(row, "oper_location");
  o["operParam"] = strVal(row, "oper_param");
  o["jsonResult"] = strVal(row, "json_result");
  o["status"] = row["status"].as<int>();
  o["errorMsg"] = strVal(row, "errorMsg");
  o["operTime"] = strVal(row, "oper_time");
  return o;
}

Json::Value logininforRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["infoId"] = row["info_id"].as<long>();
  o["userName"] = strVal(row, "user_name");
  o["ipaddr"] = strVal(row, "ipaddr");
  o["loginLocation"] = strVal(row, "login_location");
  o["browser"] = strVal(row, "browser");
  o["os"] = strVal(row, "os");
  o["status"] = strVal(row, "status");
  o["msg"] = strVal(row, "msg");
  o["loginTime"] = strVal(row, "login_time");
  o["riskScore"] = row["risk_score"].as<int>();
  o["riskDetail"] = strVal(row, "risk_detail");
  return o;
}
}  // namespace

Json::Value LogService::operLogList(const std::string& title, const std::string& operName,
                                    const std::string& businessType, const std::string& status,
                                    const std::string& beginTime, const std::string& endTime,
                                    const std::string& orderByColumn, const std::string& isAsc, long skip, long take) {
  std::string where = "1=1";
  if (!title.empty()) where += " AND title LIKE " + DbUtil::quote("%" + title + "%");
  if (!operName.empty()) where += " AND oper_name LIKE " + DbUtil::quote("%" + operName + "%");
  if (!businessType.empty()) where += " AND business_type = " + DbUtil::quote(businessType);
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);
  appendDateRange(where, "oper_time", beginTime, endTime);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM mon_oper_log WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  // 后端排序：白名单列 + 升降序，否则默认 oper_time DESC（对齐 NestJS addOrderBy operTime DESC）
  std::string orderBy = " ORDER BY ";
  if (!orderByColumn.empty() && validCol(orderByColumn))
    orderBy += orderByColumn + (isAsc == "descending" ? " DESC, " : " ASC, ");
  orderBy += "oper_time DESC";

  std::string sql = "SELECT * FROM mon_oper_log WHERE " + where + orderBy;
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(operLogRow(row));
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

void LogService::deleteOperLog(const std::vector<long>& operLogIds) {
  if (operLogIds.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM mon_oper_log WHERE oper_id IN (" + DbUtil::joinIds(operLogIds) + ")");
}

void LogService::cleanOperLog() { DbUtil::db()->execSqlSync("DELETE FROM mon_oper_log"); }

Json::Value LogService::logininforList(const std::string& ipaddr, const std::string& userName,
                                       const std::string& status, const std::string& beginTime,
                                       const std::string& endTime, const std::string& orderByColumn,
                                       const std::string& isAsc, long skip, long take) {
  std::string where = "1=1";
  if (!ipaddr.empty()) where += " AND ipaddr LIKE " + DbUtil::quote("%" + ipaddr + "%");
  if (!userName.empty()) where += " AND user_name LIKE " + DbUtil::quote("%" + userName + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);
  appendDateRange(where, "login_time", beginTime, endTime);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM mon_logininfor WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  // 后端排序：白名单列 + 升降序，否则默认 info_id DESC（NestJS 无显式默认时按主键，与 Go 一致取 info_id DESC）
  std::string orderBy = " ORDER BY ";
  if (!orderByColumn.empty() && validCol(orderByColumn))
    orderBy += orderByColumn + (isAsc == "descending" ? " DESC" : " ASC");
  else
    orderBy += "info_id DESC";

  std::string sql = "SELECT * FROM mon_logininfor WHERE " + where + orderBy;
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(logininforRow(row));
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

void LogService::deleteLogininfor(const std::vector<long>& infoIds) {
  if (infoIds.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM mon_logininfor WHERE info_id IN (" + DbUtil::joinIds(infoIds) + ")");
}

void LogService::cleanLogininfor() { DbUtil::db()->execSqlSync("DELETE FROM mon_logininfor"); }

namespace {
// UA 粗解析（对齐 NestJS UAParser 的 browser/os 名，够登录日志展示；非精确）
std::string parseBrowser(const std::string& ua) {
  if (ua.find("Edg") != std::string::npos) return "Edge";
  if (ua.find("Chrome") != std::string::npos) return "Chrome";
  if (ua.find("Firefox") != std::string::npos) return "Firefox";
  if (ua.find("Safari") != std::string::npos) return "Safari";
  return "";
}
std::string parseOs(const std::string& ua) {
  if (ua.find("Windows") != std::string::npos) return "Windows";
  if (ua.find("Mac OS") != std::string::npos || ua.find("Macintosh") != std::string::npos) return "Mac OS";
  if (ua.find("Android") != std::string::npos) return "Android";
  if (ua.find("Linux") != std::string::npos) return "Linux";
  if (ua.find("iPhone") != std::string::npos || ua.find("iOS") != std::string::npos) return "iOS";
  return "";
}
}  // namespace

void LogService::addLogininfor(const std::string& userName, const std::string& ip, const std::string& userAgent,
                               const std::string& status, const std::string& msg) {
  try {
    DbUtil::db()->execSqlSync(
        "INSERT INTO mon_logininfor (user_name, ipaddr, login_location, browser, os, status, msg, login_time) "
        "VALUES (?, ?, '', ?, ?, ?, ?, ?)",
        userName, ip, parseBrowser(userAgent), parseOs(userAgent), status, msg, DbUtil::utcNow());
  } catch (const std::exception& e) {
    std::cerr << "[logininfor] 写登录日志失败: " << e.what() << '\n';
  }
}
