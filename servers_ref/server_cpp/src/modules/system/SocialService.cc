#include "modules/system/SocialService.h"

#include <drogon/HttpClient.h>
#include <drogon/drogon.h>

#include <cstdio>
#include <iostream>
#include <map>
#include <string>

#include "common/I18nCatalog.h"
#include "common/SensitiveUtil.h"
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

// URL 组件编码（等价 JS encodeURIComponent / Uri.EscapeDataString）
std::string urlEncode(const std::string& s) {
  static const std::string unreserved =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.~";
  std::string out;
  for (unsigned char c : s) {
    if (unreserved.find(c) != std::string::npos) {
      out.push_back(static_cast<char>(c));
    } else {
      char buf[4];
      std::snprintf(buf, sizeof(buf), "%%%02X", c);
      out += buf;
    }
  }
  return out;
}

// 客户端配置行（social_client 子集，OAuth2 流程所需）
struct ClientRow {
  std::string type;
  std::string clientId;
  std::string clientSecret;
  std::string authorizeUrl;
  std::string tokenUrl;
  std::string userInfoUrl;
  std::string scope;
  std::string openidField;
  std::string nicknameField;
  std::string avatarField;
};

// 取启用中的客户端配置，缺失/停用抛业务异常（文案对齐 NestJS getClient）
ClientRow getClient(const std::string& type, const std::string& lang) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT type, client_id, client_secret, authorize_url, token_url, user_info_url, scope, openid_field, "
      "nickname_field, avatar_field FROM social_client WHERE type = ? AND status = '0'",
      type);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 社交平台[type]未配置或已停用
  const Row& row = r[0];
  ClientRow c;
  c.type = row["type"].as<std::string>();
  c.clientId = row["client_id"].as<std::string>();
  c.clientSecret = row["client_secret"].as<std::string>();
  c.authorizeUrl = row["authorize_url"].as<std::string>();
  c.tokenUrl = row["token_url"].as<std::string>();
  c.userInfoUrl = row["user_info_url"].as<std::string>();
  c.scope = row["scope"].as<std::string>();
  c.openidField = row["openid_field"].as<std::string>();
  c.nicknameField = row["nickname_field"].as<std::string>();
  c.avatarField = row["avatar_field"].as<std::string>();
  return c;
}

// 同步 HTTP 请求，返回响应体；失败返回空串（对齐 NestJS .json().catch(()=>({})) 容错）
std::string httpRequest(const std::string& url, drogon::HttpMethod method,
                        const std::map<std::string, std::string>& headers, const std::string& body,
                        const std::string& contentType) {
  try {
    std::string scheme, hostPort, pathQuery;
    auto schemeEnd = url.find("://");
    size_t hostStart = 0;
    if (schemeEnd != std::string::npos) {
      scheme = url.substr(0, schemeEnd);
      hostStart = schemeEnd + 3;
    }
    auto pathStart = url.find('/', hostStart);
    if (pathStart == std::string::npos) {
      hostPort = url.substr(hostStart);
      pathQuery = "/";
    } else {
      hostPort = url.substr(hostStart, pathStart - hostStart);
      pathQuery = url.substr(pathStart);
    }
    std::string origin = (scheme.empty() ? "https" : scheme) + "://" + hostPort;
    auto client = drogon::HttpClient::newHttpClient(origin);
    auto req = drogon::HttpRequest::newHttpRequest();
    req->setMethod(method);
    req->setPath(pathQuery);
    for (const auto& kv : headers) req->addHeader(kv.first, kv.second);
    if (!body.empty()) {
      req->setBody(body);
      if (!contentType.empty()) req->setContentTypeString(contentType);
    }
    auto result = client->sendRequest(req, 15.0);
    if (result.first == drogon::ReqResult::Ok && result.second) return std::string(result.second->getBody());
    std::cerr << "[OAuth2] request failed result=" << static_cast<int>(result.first) << '\n';
  } catch (const std::exception& e) {
    std::cerr << "[OAuth2] " << e.what() << '\n';
  }
  return "";
}

Json::Value parseJson(const std::string& body) {
  Json::Value root;
  Json::Reader reader;
  if (body.empty() || !reader.parse(body, root)) return Json::Value(Json::objectValue);
  return root;
}

// 从 JSON 顶层取字段转字符串（对齐 NestJS String(json[field] ?? '')）
std::string readJsonString(const Json::Value& json, const std::string& field) {
  if (!json.isObject() || !json.isMember(field) || json[field].isNull()) return "";
  const Json::Value& v = json[field];
  if (v.isString()) return v.asString();
  if (v.isObject() || v.isArray()) {
    Json::StreamWriterBuilder b;
    b["indentation"] = "";
    return Json::writeString(b, v);
  }
  return v.asString();
}
}  // namespace

std::string SocialService::buildAuthorizeUrl(const std::string& type, const std::string& redirectUri,
                                             const std::string& state) {
  const std::string lang = Env::get().i18nDefaultLang;
  ClientRow client = getClient(type, lang);
  std::string query = "client_id=" + urlEncode(client.clientId) +
                      "&redirect_uri=" + urlEncode(redirectUri) + "&response_type=code" +
                      "&scope=" + urlEncode(client.scope) +
                      "&state=" + urlEncode(state);
  return client.authorizeUrl + "?" + query;
}

long SocialService::exchangeUser(const std::string& type, const std::string& code, const std::string& redirectUri) {
  const std::string lang = Env::get().i18nDefaultLang;
  ClientRow client = getClient(type, lang);

  // 1) 授权码换 access_token（application/x-www-form-urlencoded + Accept: application/json）
  std::string form = "client_id=" + urlEncode(client.clientId) +
                     "&client_secret=" + urlEncode(client.clientSecret) +
                     "&code=" + urlEncode(code) + "&grant_type=authorization_code" +
                     "&redirect_uri=" + urlEncode(redirectUri);
  std::string tokenBody = httpRequest(client.tokenUrl, drogon::Post, {{"Accept", "application/json"}}, form,
                                      "application/x-www-form-urlencoded");
  Json::Value tokenJson = parseJson(tokenBody);
  std::string accessToken = readJsonString(tokenJson, "access_token");
  if (accessToken.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 获取访问令牌失败

  // 2) 拉用户信息（Bearer access_token）
  std::string userBody = httpRequest(client.userInfoUrl, drogon::Get,
                                     {{"Authorization", "Bearer " + accessToken}, {"Accept", "application/json"}}, "",
                                     "");
  Json::Value userInfo = parseJson(userBody);
  std::string openid = readJsonString(userInfo, client.openidField);
  if (openid.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 获取社交用户标识失败
  std::string nickname = readJsonString(userInfo, client.nicknameField);
  std::string avatar = readJsonString(userInfo, client.avatarField);
  std::string rawInfo;
  {
    Json::StreamWriterBuilder b;
    b["indentation"] = "";
    rawInfo = Json::writeString(b, userInfo);
    if (!rawInfo.empty() && rawInfo.back() == '\n') rawInfo.pop_back();
  }

  // 3) upsert 社交用户
  std::string now = DbUtil::utcNow();
  Result exist = DbUtil::db()->execSqlSync(
      "SELECT id FROM social_user WHERE client_type = ? AND openid = ?", type, openid);
  if (!exist.empty()) {
    long id = exist[0]["id"].as<long>();
    DbUtil::db()->execSqlSync(
        "UPDATE social_user SET nickname=?, avatar=?, raw_info=?, update_time=? WHERE id=?", nickname, avatar,
        rawInfo, now, id);
    return id;
  }
  DbUtil::db()->execSqlSync(
      "INSERT INTO social_user (client_type, openid, nickname, avatar, raw_info, create_time, update_time) "
      "VALUES (?, ?, ?, ?, ?, ?, ?)",
      type, openid, nickname, avatar, rawInfo, now, now);
  Result idr = DbUtil::db()->execSqlSync("SELECT LAST_INSERT_ID() AS id");
  return idr[0]["id"].as<long>();
}

std::optional<long> SocialService::resolveLoginUser(const std::string& type, const std::string& code,
                                                    const std::string& redirectUri) {
  long socialUserId = exchangeUser(type, code, redirectUri);
  Result r = DbUtil::db()->execSqlSync(
      "SELECT user_id FROM social_user_bind WHERE client_type = ? AND social_user_id = ?", type, socialUserId);
  if (r.empty()) return std::nullopt;
  return r[0]["user_id"].as<long>();
}

void SocialService::bind(long userId, const std::string& type, const std::string& code,
                         const std::string& redirectUri) {
  const std::string lang = Env::get().i18nDefaultLang;
  long socialUserId = exchangeUser(type, code, redirectUri);
  Result exist = DbUtil::db()->execSqlSync(
      "SELECT user_id FROM social_user_bind WHERE client_type = ? AND social_user_id = ?", type, socialUserId);
  if (!exist.empty()) {
    if (exist[0]["user_id"].as<long>() != userId)
      throw ApiException(I18n::t("common.fail", lang), 500);  // 该社交账号已绑定其他用户
    return;
  }
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO social_user_bind (user_id, client_type, social_user_id, create_time, update_time) "
      "VALUES (?, ?, ?, ?, ?)",
      userId, type, socialUserId, now, now);
}

void SocialService::unbind(long userId, const std::string& type) {
  DbUtil::db()->execSqlSync("DELETE FROM social_user_bind WHERE user_id = ? AND client_type = ?", userId, type);
}

Json::Value SocialService::myBinds(long userId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, user_id, client_type, social_user_id, create_time FROM social_user_bind WHERE user_id = ?",
      userId);
  Json::Value arr(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["userId"] = row["user_id"].as<long>();
    o["clientType"] = row["client_type"].as<std::string>();
    o["socialUserId"] = row["social_user_id"].as<long>();
    o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    arr.append(o);
  }
  return arr;
}

// ========== 客户端配置 ==========

void SocialService::addClient(const Json::Value& body, const std::string& userName) {
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO social_client (name, type, client_id, client_secret, authorize_url, token_url, user_info_url, "
      "scope, openid_field, nickname_field, avatar_field, status, remark, create_by, update_by, create_time, "
      "update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
      js(body, "name"), js(body, "type"), js(body, "clientId"), js(body, "clientSecret"), js(body, "authorizeUrl"),
      js(body, "tokenUrl"), js(body, "userInfoUrl"), js(body, "scope"), js(body, "openidField", "id"),
      js(body, "nicknameField", "name"), js(body, "avatarField", "avatar_url"), js(body, "status", "0"),
      js(body, "remark"), userName, userName, now, now);
}

void SocialService::updateClient(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long id = ji(body, "id", 0);
  Result r = DbUtil::db()->execSqlSync("SELECT client_secret FROM social_client WHERE id = ?", id);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 客户端配置不存在
  // 出参已打码：clientSecret 留空或回传打码值时保持原值不覆盖
  std::string clientSecret = js(body, "clientSecret");
  if (SensitiveUtil::isMaskedOrEmpty(clientSecret)) clientSecret = r[0]["client_secret"].as<std::string>();
  DbUtil::db()->execSqlSync(
      "UPDATE social_client SET name=?, type=?, client_id=?, client_secret=?, authorize_url=?, token_url=?, "
      "user_info_url=?, scope=?, openid_field=?, nickname_field=?, avatar_field=?, status=?, update_by=?, "
      "update_time=? WHERE id=?",
      js(body, "name"), js(body, "type"), js(body, "clientId"), clientSecret, js(body, "authorizeUrl"),
      js(body, "tokenUrl"), js(body, "userInfoUrl"), js(body, "scope"), js(body, "openidField", "id"),
      js(body, "nicknameField", "name"), js(body, "avatarField", "avatar_url"), js(body, "status", "0"), userName,
      DbUtil::utcNow(), id);
}

void SocialService::deleteClient(const std::vector<long>& ids) {
  if (ids.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM social_client WHERE id IN (" + DbUtil::joinIds(ids) + ")");
}

Json::Value SocialService::clientList(const std::string& name, const std::string& status, long skip, long take) {
  std::string where = "1=1";
  if (!name.empty()) where += " AND name LIKE " + DbUtil::quote("%" + name + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM social_client WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, name, type, client_id, client_secret, authorize_url, token_url, user_info_url, scope, "
      "openid_field, nickname_field, avatar_field, status, create_time, create_by, remark FROM social_client WHERE " +
      where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["name"] = row["name"].as<std::string>();
    o["type"] = row["type"].as<std::string>();
    o["clientId"] = row["client_id"].as<std::string>();
    o["clientSecret"] = SensitiveUtil::maskPassword(row["client_secret"].as<std::string>());
    o["authorizeUrl"] = row["authorize_url"].as<std::string>();
    o["tokenUrl"] = row["token_url"].as<std::string>();
    o["userInfoUrl"] = row["user_info_url"].as<std::string>();
    o["scope"] = row["scope"].as<std::string>();
    o["openidField"] = row["openid_field"].as<std::string>();
    o["nicknameField"] = row["nickname_field"].as<std::string>();
    o["avatarField"] = row["avatar_field"].as<std::string>();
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

Json::Value SocialService::findClientById(long id) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, name, type, client_id, client_secret, authorize_url, token_url, user_info_url, scope, "
      "openid_field, nickname_field, avatar_field, status, create_time, create_by, remark FROM social_client "
      "WHERE id = ?",
      id);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["name"] = row["name"].as<std::string>();
  o["type"] = row["type"].as<std::string>();
  o["clientId"] = row["client_id"].as<std::string>();
  o["clientSecret"] = SensitiveUtil::maskPassword(row["client_secret"].as<std::string>());
  o["authorizeUrl"] = row["authorize_url"].as<std::string>();
  o["tokenUrl"] = row["token_url"].as<std::string>();
  o["userInfoUrl"] = row["user_info_url"].as<std::string>();
  o["scope"] = row["scope"].as<std::string>();
  o["openidField"] = row["openid_field"].as<std::string>();
  o["nicknameField"] = row["nickname_field"].as<std::string>();
  o["avatarField"] = row["avatar_field"].as<std::string>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}
