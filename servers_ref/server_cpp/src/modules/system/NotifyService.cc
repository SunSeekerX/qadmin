#include "modules/system/NotifyService.h"

#include <drogon/drogon.h>

#include <regex>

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

// 纯函数：模板渲染 {key} → params[key]，缺失保留占位（对齐 NestJS render）
std::string render(const std::string& content, const Json::Value& params) {
  if (!params.isObject()) return content;
  static const std::regex re("\\{(\\w+)\\}");
  std::string out;
  auto begin = std::sregex_iterator(content.begin(), content.end(), re);
  auto end = std::sregex_iterator();
  size_t last = 0;
  for (auto it = begin; it != end; ++it) {
    const std::smatch& m = *it;
    out += content.substr(last, m.position() - last);
    std::string key = m[1].str();
    if (params.isMember(key) && !params[key].isNull()) {
      const Json::Value& v = params[key];
      out += v.isString() ? v.asString() : (v.isObject() || v.isArray() ? m.str() : v.asString());
    } else {
      out += m.str();
    }
    last = m.position() + m.length();
  }
  out += content.substr(last);
  return out;
}
}  // namespace

void NotifyService::send(const std::string& code, long userId, const Json::Value& params) {
  const std::string lang = Env::get().i18nDefaultLang;
  Result t = DbUtil::db()->execSqlSync(
      "SELECT id, nickname, content, type FROM notify_template WHERE code = ? AND status = '0'", code);
  if (t.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 通知模板不存在或已停用
  const Row& tpl = t[0];
  long templateId = tpl["id"].as<long>();
  std::string nickname = tpl["nickname"].as<std::string>();
  std::string type = tpl["type"].as<std::string>();
  std::string content = render(tpl["content"].as<std::string>(), params);

  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO notify_message (user_id, template_id, template_code, template_nickname, template_content, "
      "template_type, read_status, create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, '0', ?, ?)",
      userId, templateId, code, nickname, content, type, now, now);
}

Json::Value NotifyService::myList(long userId, const std::string& readStatus, long skip, long take) {
  std::string where = "user_id = " + std::to_string(userId);
  if (!readStatus.empty()) where += " AND read_status = " + DbUtil::quote(readStatus);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM notify_message WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, user_id, template_id, template_code, template_nickname, template_content, template_type, "
      "read_status, read_time, create_time FROM notify_message WHERE " +
      where + " ORDER BY id DESC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["userId"] = row["user_id"].as<long>();
    o["templateId"] = row["template_id"].as<long>();
    o["templateCode"] = row["template_code"].as<std::string>();
    o["templateNickname"] = row["template_nickname"].as<std::string>();
    o["templateContent"] = row["template_content"].as<std::string>();
    o["templateType"] = row["template_type"].as<std::string>();
    o["readStatus"] = row["read_status"].as<std::string>();
    o["readTime"] = row["read_time"].isNull() ? "" : row["read_time"].as<std::string>();
    o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    rows.append(o);
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

long NotifyService::unreadCount(long userId) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT COUNT(*) AS total FROM notify_message WHERE user_id = ? AND read_status = '0'", userId);
  return r[0]["total"].as<long>();
}

void NotifyService::markRead(long userId, const std::vector<long>& ids) {
  if (ids.empty()) return;
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "UPDATE notify_message SET read_status='1', read_time=?, update_time=? WHERE user_id=? AND read_status='0' "
      "AND id IN (" + DbUtil::joinIds(ids) + ")",
      now, now, userId);
}

void NotifyService::markAllRead(long userId) {
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "UPDATE notify_message SET read_status='1', read_time=?, update_time=? WHERE user_id=? AND read_status='0'", now,
      now, userId);
}

void NotifyService::deleteMessage(long userId, const std::vector<long>& ids) {
  if (ids.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM notify_message WHERE user_id=? AND id IN (" + DbUtil::joinIds(ids) + ")",
                            userId);
}

void NotifyService::addTemplate(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  std::string code = js(body, "code");
  Result exist = DbUtil::db()->execSqlSync("SELECT id FROM notify_template WHERE code = ?", code);
  if (!exist.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 模板编码已存在
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO notify_template (name, code, nickname, content, type, status, remark, create_by, update_by, "
      "create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
      js(body, "name"), code, js(body, "nickname"), js(body, "content"), js(body, "type", "system"),
      js(body, "status", "0"), js(body, "remark"), userName, userName, now, now);
}

void NotifyService::updateTemplate(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long id = ji(body, "id", 0);
  Result r = DbUtil::db()->execSqlSync("SELECT id FROM notify_template WHERE id = ?", id);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 模板不存在
  DbUtil::db()->execSqlSync(
      "UPDATE notify_template SET name=?, code=?, nickname=?, content=?, type=?, status=?, update_by=?, "
      "update_time=? WHERE id=?",
      js(body, "name"), js(body, "code"), js(body, "nickname"), js(body, "content"), js(body, "type", "system"),
      js(body, "status", "0"), userName, DbUtil::utcNow(), id);
}

void NotifyService::deleteTemplate(const std::vector<long>& ids) {
  if (ids.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM notify_template WHERE id IN (" + DbUtil::joinIds(ids) + ")");
}

Json::Value NotifyService::templateList(const std::string& name, const std::string& code, const std::string& status,
                                        long skip, long take) {
  std::string where = "1=1";
  if (!name.empty()) where += " AND name LIKE " + DbUtil::quote("%" + name + "%");
  if (!code.empty()) where += " AND code LIKE " + DbUtil::quote("%" + code + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM notify_template WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, name, code, nickname, content, type, status, create_time, create_by, remark FROM notify_template "
      "WHERE " +
      where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["name"] = row["name"].as<std::string>();
    o["code"] = row["code"].as<std::string>();
    o["nickname"] = row["nickname"].as<std::string>();
    o["content"] = row["content"].as<std::string>();
    o["type"] = row["type"].as<std::string>();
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

Json::Value NotifyService::findTemplateById(long id) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, name, code, nickname, content, type, status, create_time, create_by, remark FROM notify_template "
      "WHERE id = ?",
      id);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["name"] = row["name"].as<std::string>();
  o["code"] = row["code"].as<std::string>();
  o["nickname"] = row["nickname"].as<std::string>();
  o["content"] = row["content"].as<std::string>();
  o["type"] = row["type"].as<std::string>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}
