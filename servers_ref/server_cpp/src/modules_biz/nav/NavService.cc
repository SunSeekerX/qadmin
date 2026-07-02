#include "modules_biz/nav/NavService.h"

#include <drogon/HttpClient.h>
#include <drogon/drogon.h>

#include <cstdio>
#include <algorithm>
#include <iostream>
#include <regex>
#include <string>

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

// 分类行 → JSON（列表/详情用）
Json::Value categoryToJson(const Row& row) {
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["name"] = row["name"].as<std::string>();
  o["sort"] = row["sort"].as<int>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["updateTime"] = row["update_time"].isNull() ? "" : row["update_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["updateBy"] = row["update_by"].as<std::string>();
  o["remark"] = row["remark"].as<std::string>();
  return o;
}

// 网站行 → JSON（DB 列 categoryId 为 camelCase）
Json::Value websiteToJson(const Row& row) {
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["name"] = row["name"].as<std::string>();
  o["description"] = row["description"].as<std::string>();
  o["url"] = row["url"].as<std::string>();
  o["color"] = row["color"].isNull() ? Json::Value(Json::nullValue) : Json::Value(row["color"].as<std::string>());
  o["sort"] = row["sort"].as<int>();
  o["categoryId"] = row["categoryId"].as<long>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["updateTime"] = row["update_time"].isNull() ? "" : row["update_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["updateBy"] = row["update_by"].as<std::string>();
  o["remark"] = row["remark"].as<std::string>();
  return o;
}

// SSRF 字面量黑名单（对齐 NestJS isBlockedSsrfHost；按字面量判断，不做 DNS 解析）
bool isBlockedSsrfHost(const std::string& hostname) {
  std::string host = hostname;
  std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return std::tolower(c); });
  if (!host.empty() && host.front() == '[') host.erase(0, 1);
  if (!host.empty() && host.back() == ']') host.pop_back();
  auto endsWith = [&](const std::string& suf) {
    return host.size() >= suf.size() && host.compare(host.size() - suf.size(), suf.size(), suf) == 0;
  };
  if (host == "localhost" || host == "::1" || endsWith(".local") || endsWith(".internal")) return true;
  std::smatch m;
  static const std::regex ipv4(R"(^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$)");
  if (!std::regex_match(host, m, ipv4)) return false;
  int a = std::stoi(m[1]);
  int b = std::stoi(m[2]);
  if (a == 0 || a == 127 || a == 10) return true;
  if (a == 172 && b >= 16 && b <= 31) return true;
  if (a == 192 && b == 168) return true;
  if (a == 169 && b == 254) return true;
  return false;
}

// 解析 URL 取 scheme/host（仅用于 SSRF/favicon，简化版）
bool parseUrlHost(const std::string& url, std::string& scheme, std::string& host) {
  auto schemeEnd = url.find("://");
  if (schemeEnd == std::string::npos) return false;
  scheme = url.substr(0, schemeEnd);
  std::string rest = url.substr(schemeEnd + 3);
  size_t hostEnd = rest.find_first_of("/?#");
  std::string authority = hostEnd == std::string::npos ? rest : rest.substr(0, hostEnd);
  // 去掉 user:pass@
  auto at = authority.rfind('@');
  if (at != std::string::npos) authority = authority.substr(at + 1);
  // 去掉端口（IPv6 用 [] 包裹，端口在 ] 之后）
  if (!authority.empty() && authority.front() == '[') {
    auto close = authority.find(']');
    host = close == std::string::npos ? authority : authority.substr(0, close + 1);
  } else {
    auto colon = authority.find(':');
    host = colon == std::string::npos ? authority : authority.substr(0, colon);
  }
  return !host.empty();
}
}  // namespace

// ========== 前端展示完整数据 ==========

Json::Value NavService::getFullNavData() {
  auto db = DbUtil::db();
  Result cats = db->execSqlSync("SELECT id, name, sort FROM biz_nav_category ORDER BY sort ASC");
  Result sites = db->execSqlSync(
      "SELECT id, name, description, url, color, sort, categoryId FROM biz_nav_website ORDER BY sort ASC");

  Json::Value data(Json::arrayValue);
  for (const auto& cat : cats) {
    long catId = cat["id"].as<long>();
    Json::Value item(Json::objectValue);
    item["id"] = catId;
    item["name"] = cat["name"].as<std::string>();
    item["sort"] = cat["sort"].as<int>();
    Json::Value items(Json::arrayValue);
    for (const auto& site : sites) {
      if (site["categoryId"].as<long>() != catId) continue;
      Json::Value w(Json::objectValue);
      w["id"] = site["id"].as<long>();
      w["name"] = site["name"].as<std::string>();
      w["description"] = site["description"].as<std::string>();
      w["url"] = site["url"].as<std::string>();
      w["color"] = site["color"].isNull() ? Json::Value(Json::nullValue) : Json::Value(site["color"].as<std::string>());
      w["sort"] = site["sort"].as<int>();
      items.append(w);
    }
    item["items"] = items;
    data.append(item);
  }
  return data;
}

// ========== 分类 ==========

Json::Value NavService::getCategoriesPaging(long skip, long take) {
  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM biz_nav_category");
  long total = cnt[0]["total"].as<long>();
  std::string sql =
      "SELECT id, name, sort, create_time, update_time, create_by, update_by, remark FROM biz_nav_category "
      "ORDER BY sort ASC, create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(categoryToJson(row));
  Json::Value out(Json::objectValue);
  out["rows"] = rows;
  out["total"] = static_cast<Json::Int64>(total);
  return out;
}

Json::Value NavService::getCategoryById(long id) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, name, sort, create_time, update_time, create_by, update_by, remark FROM biz_nav_category "
      "WHERE id = ?",
      id);
  if (r.empty()) throw ApiException("分类ID " + std::to_string(id) + " 不存在", 500);
  return categoryToJson(r[0]);
}

Json::Value NavService::createCategory(const Json::Value& body, const std::string& userName) {
  std::string now = DbUtil::utcNow();
  Result r = DbUtil::db()->execSqlSync(
      "INSERT INTO biz_nav_category (name, sort, remark, create_by, update_by, create_time, update_time) "
      "VALUES (?, ?, ?, ?, ?, ?, ?)",
      js(body, "name"), static_cast<int>(ji(body, "sort", 0)), js(body, "remark"), userName, userName, now, now);
  return getCategoryById(r.insertId());
}

Json::Value NavService::updateCategory(long id, const Json::Value& body, const std::string& userName) {
  getCategoryById(id);  // 确保存在
  std::string sets;
  std::vector<std::string> vals;
  if (body.isMember("name") && !body["name"].isNull()) sets += "name = " + DbUtil::quote(js(body, "name")) + ", ";
  if (body.isMember("sort") && !body["sort"].isNull()) sets += "sort = " + std::to_string(ji(body, "sort")) + ", ";
  if (body.isMember("remark") && !body["remark"].isNull()) sets += "remark = " + DbUtil::quote(js(body, "remark")) + ", ";
  sets += "update_by = " + DbUtil::quote(userName) + ", update_time = " + DbUtil::quote(DbUtil::utcNow());
  DbUtil::db()->execSqlSync("UPDATE biz_nav_category SET " + sets + " WHERE id = " + std::to_string(id));
  return getCategoryById(id);
}

void NavService::deleteCategory(long id) {
  getCategoryById(id);  // 确保存在
  auto db = DbUtil::db();
  db->execSqlSync("DELETE FROM biz_nav_website WHERE categoryId = ?", id);
  db->execSqlSync("DELETE FROM biz_nav_category WHERE id = ?", id);
}

void NavService::deleteCategoryByIds(const std::vector<long>& ids) {
  if (ids.empty()) return;
  std::string idList = DbUtil::joinIds(ids);
  auto db = DbUtil::db();
  db->execSqlSync("DELETE FROM biz_nav_website WHERE categoryId IN (" + idList + ")");
  db->execSqlSync("DELETE FROM biz_nav_category WHERE id IN (" + idList + ")");
}

// ========== 网站 ==========

Json::Value NavService::getWebsites() {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, name, description, url, color, sort, categoryId, create_time, update_time, create_by, "
      "update_by, remark FROM biz_nav_website ORDER BY sort ASC");
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(websiteToJson(row));
  return rows;
}

Json::Value NavService::getWebsiteById(long id) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, name, description, url, color, sort, categoryId, create_time, update_time, create_by, "
      "update_by, remark FROM biz_nav_website WHERE id = ?",
      id);
  if (r.empty()) throw ApiException("网站ID " + std::to_string(id) + " 不存在", 500);
  return websiteToJson(r[0]);
}

Json::Value NavService::getWebsitesByCategory(long categoryId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, name, description, url, color, sort, categoryId, create_time, update_time, create_by, "
      "update_by, remark FROM biz_nav_website WHERE categoryId = ? ORDER BY sort ASC",
      categoryId);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(websiteToJson(row));
  return rows;
}

Json::Value NavService::getWebsitesByCategoryPaging(long categoryId, long skip, long take) {
  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM biz_nav_website WHERE categoryId = ?", categoryId);
  long total = cnt[0]["total"].as<long>();
  std::string sql =
      "SELECT id, name, description, url, color, sort, categoryId, create_time, update_time, create_by, "
      "update_by, remark FROM biz_nav_website WHERE categoryId = " +
      std::to_string(categoryId) + " ORDER BY sort ASC, create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) rows.append(websiteToJson(row));
  Json::Value out(Json::objectValue);
  out["rows"] = rows;
  out["total"] = static_cast<Json::Int64>(total);
  return out;
}

Json::Value NavService::createWebsite(const Json::Value& body, const std::string& userName) {
  getCategoryById(ji(body, "categoryId"));  // 校验分类存在
  std::string now = DbUtil::utcNow();
  // color 可空：未传则写 NULL
  bool hasColor = body.isMember("color") && !body["color"].isNull();
  long newId;
  if (hasColor) {
    auto r = DbUtil::db()->execSqlSync(
        "INSERT INTO biz_nav_website (name, description, url, color, sort, categoryId, remark, create_by, "
        "update_by, create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        js(body, "name"), js(body, "description"), js(body, "url"), js(body, "color"),
        static_cast<int>(ji(body, "sort", 0)), ji(body, "categoryId"), js(body, "remark"), userName, userName, now,
        now);
    newId = r.insertId();
  } else {
    auto r = DbUtil::db()->execSqlSync(
        "INSERT INTO biz_nav_website (name, description, url, sort, categoryId, remark, create_by, update_by, "
        "create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        js(body, "name"), js(body, "description"), js(body, "url"), static_cast<int>(ji(body, "sort", 0)),
        ji(body, "categoryId"), js(body, "remark"), userName, userName, now, now);
    newId = r.insertId();
  }
  return getWebsiteById(newId);
}

Json::Value NavService::updateWebsite(long id, const Json::Value& body, const std::string& userName) {
  getWebsiteById(id);  // 确保存在
  if (body.isMember("categoryId") && !body["categoryId"].isNull()) getCategoryById(ji(body, "categoryId"));
  std::string sets;
  if (body.isMember("name") && !body["name"].isNull()) sets += "name = " + DbUtil::quote(js(body, "name")) + ", ";
  if (body.isMember("description") && !body["description"].isNull())
    sets += "description = " + DbUtil::quote(js(body, "description")) + ", ";
  if (body.isMember("url") && !body["url"].isNull()) sets += "url = " + DbUtil::quote(js(body, "url")) + ", ";
  if (body.isMember("color") && !body["color"].isNull()) sets += "color = " + DbUtil::quote(js(body, "color")) + ", ";
  if (body.isMember("sort") && !body["sort"].isNull()) sets += "sort = " + std::to_string(ji(body, "sort")) + ", ";
  if (body.isMember("categoryId") && !body["categoryId"].isNull())
    sets += "categoryId = " + std::to_string(ji(body, "categoryId")) + ", ";
  if (body.isMember("remark") && !body["remark"].isNull())
    sets += "remark = " + DbUtil::quote(js(body, "remark")) + ", ";
  sets += "update_by = " + DbUtil::quote(userName) + ", update_time = " + DbUtil::quote(DbUtil::utcNow());
  DbUtil::db()->execSqlSync("UPDATE biz_nav_website SET " + sets + " WHERE id = " + std::to_string(id));
  return getWebsiteById(id);
}

void NavService::deleteWebsiteById(long id) {
  getWebsiteById(id);  // 确保存在
  DbUtil::db()->execSqlSync("DELETE FROM biz_nav_website WHERE id = ?", id);
}

void NavService::deleteWebsiteByIds(const std::vector<long>& ids) {
  if (ids.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM biz_nav_website WHERE id IN (" + DbUtil::joinIds(ids) + ")");
}

// ========== 通用 ==========

void NavService::updateSort(const std::string& type, long id, long sort) {
  std::string table = type == "category" ? "biz_nav_category" : "biz_nav_website";
  DbUtil::db()->execSqlSync("UPDATE " + table + " SET sort = ?, update_time = ? WHERE id = ?", static_cast<int>(sort),
                            DbUtil::utcNow(), id);
}

// 检查 URL 是否有效（用户输入边界：SSRF 字面量拦截 + 5s 超时 HEAD，不跟随重定向）
bool NavService::checkUrl(const std::string& url) {
  try {
    std::string scheme, host;
    if (!parseUrlHost(url, scheme, host)) return false;
    if (isBlockedSsrfHost(host)) return false;
    // 构造 origin（scheme://authority）+ path
    std::string rest = url.substr(scheme.size() + 3);
    size_t pathStart = rest.find_first_of("/?#");
    std::string authority = pathStart == std::string::npos ? rest : rest.substr(0, pathStart);
    std::string pathQuery = pathStart == std::string::npos ? "/" : rest.substr(pathStart);
    auto client = drogon::HttpClient::newHttpClient(scheme + "://" + authority);
    auto req = drogon::HttpRequest::newHttpRequest();
    req->setMethod(drogon::Head);
    req->setPath(pathQuery);
    auto result = client->sendRequest(req, 5.0);
    if (result.first != drogon::ReqResult::Ok || !result.second) return false;
    int code = result.second->getStatusCode();
    return code >= 200 && code < 400;
  } catch (const std::exception& e) {
    std::cerr << "[nav.checkUrl] " << e.what() << '\n';
    return false;
  }
}

// 获取网站图标（对齐 NestJS：返回 google s2 favicons URL）
std::string NavService::getFavicon(const std::string& url) {
  std::string scheme, host;
  if (!parseUrlHost(url, scheme, host)) return "";
  return "https://www.google.com/s2/favicons?domain=" + host + "&sz=64";
}
