#include "modules/system/MailService.h"

#include <drogon/drogon.h>

#include <regex>

#include "common/I18nCatalog.h"
#include "common/SensitiveUtil.h"
#include "common/DbUtil.h"
#include "modules/system/MailSender.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}
long ji(const Json::Value& b, const char* k, long def = 0) {
  return b.isMember(k) && !b[k].isNull() ? b[k].asInt64() : def;
}

// 纯函数：模板渲染 {key} → params[key]，缺失保留占位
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
      out += (v.isObject() || v.isArray()) ? m.str() : v.asString();
    } else {
      out += m.str();
    }
    last = m.position() + m.length();
  }
  out += content.substr(last);
  return out;
}
}  // namespace

Json::Value MailService::send(const std::string& to, const std::string& templateCode, const Json::Value& params) {
  const std::string lang = Env::get().i18nDefaultLang;
  Result t = DbUtil::db()->execSqlSync(
      "SELECT id, nickname, title, content, account_id FROM mail_template WHERE code = ? AND status = '0'",
      templateCode);
  if (t.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 邮件模板不存在或已停用
  long templateId = t[0]["id"].as<long>();
  long accountId = t[0]["account_id"].as<long>();
  std::string nickname = t[0]["nickname"].as<std::string>();
  std::string title = render(t[0]["title"].as<std::string>(), params);
  std::string content = render(t[0]["content"].as<std::string>(), params);

  Result a = DbUtil::db()->execSqlSync(
      "SELECT id, mail, username, password, host, port, `ssl` FROM mail_account WHERE id = ? AND status = '0'",
      accountId);
  if (a.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 邮箱账号不存在或已停用
  MailAccountRow account;
  account.mail = a[0]["mail"].as<std::string>();
  account.username = a[0]["username"].as<std::string>();
  account.password = a[0]["password"].as<std::string>();
  account.host = a[0]["host"].as<std::string>();
  account.port = a[0]["port"].as<int>();
  account.ssl = a[0]["ssl"].as<std::string>();

  MailSendResult result = MailSender::send(account, to, title, content, nickname);
  std::string err = result.error.size() > 512 ? result.error.substr(0, 512) : result.error;
  DbUtil::db()->execSqlSync(
      "INSERT INTO mail_log (account_id, template_id, template_code, to_mail, title, content, send_status, "
      "error_msg, create_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
      accountId, templateId, templateCode, to, title, content, result.success ? "1" : "2", err, DbUtil::utcNow());

  Json::Value out(Json::objectValue);
  out["success"] = result.success;
  if (!result.success) out["error"] = result.error;
  return out;
}

// ========== 账号 ==========

void MailService::addAccount(const Json::Value& body, const std::string& userName) {
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO mail_account (name, mail, username, password, host, port, `ssl`, status, remark, create_by, "
      "update_by, create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
      js(body, "name"), js(body, "mail"), js(body, "username"), js(body, "password"), js(body, "host"),
      static_cast<long>(ji(body, "port", 465)), js(body, "ssl", "1"), js(body, "status", "0"), js(body, "remark"),
      userName, userName, now, now);
}

void MailService::updateAccount(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long id = ji(body, "id", 0);
  Result r = DbUtil::db()->execSqlSync("SELECT password FROM mail_account WHERE id = ?", id);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 账号不存在
  // 出参已打码：留空或回传打码值时保持原密码不覆盖
  std::string password = js(body, "password");
  if (SensitiveUtil::isMaskedOrEmpty(password)) password = r[0]["password"].as<std::string>();
  DbUtil::db()->execSqlSync(
      "UPDATE mail_account SET name=?, mail=?, username=?, password=?, host=?, port=?, `ssl`=?, status=?, "
      "update_by=?, update_time=? WHERE id=?",
      js(body, "name"), js(body, "mail"), js(body, "username"), password, js(body, "host"),
      static_cast<long>(ji(body, "port", 465)), js(body, "ssl", "1"), js(body, "status", "0"), userName,
      DbUtil::utcNow(), id);
}

void MailService::deleteAccount(const std::vector<long>& ids) {
  if (ids.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM mail_account WHERE id IN (" + DbUtil::joinIds(ids) + ")");
}

Json::Value MailService::accountList(const std::string& mail, const std::string& status, long skip, long take) {
  std::string where = "1=1";
  if (!mail.empty()) where += " AND mail LIKE " + DbUtil::quote("%" + mail + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM mail_account WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, name, mail, username, password, host, port, `ssl`, status, create_time, create_by, remark "
      "FROM mail_account WHERE " +
      where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["name"] = row["name"].as<std::string>();
    o["mail"] = row["mail"].as<std::string>();
    o["username"] = row["username"].as<std::string>();
    o["password"] = SensitiveUtil::maskPassword(row["password"].as<std::string>());
    o["host"] = row["host"].as<std::string>();
    o["port"] = row["port"].as<int>();
    o["ssl"] = row["ssl"].as<std::string>();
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

Json::Value MailService::accountEnabledList() {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, name, mail FROM mail_account WHERE status = '0' ORDER BY create_time ASC");
  Json::Value arr(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["name"] = row["name"].as<std::string>();
    o["mail"] = row["mail"].as<std::string>();
    arr.append(o);
  }
  return arr;
}

Json::Value MailService::findAccountById(long id) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, name, mail, username, password, host, port, `ssl`, status, create_time, create_by, remark "
      "FROM mail_account WHERE id = ?",
      id);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["name"] = row["name"].as<std::string>();
  o["mail"] = row["mail"].as<std::string>();
  o["username"] = row["username"].as<std::string>();
  o["password"] = SensitiveUtil::maskPassword(row["password"].as<std::string>());
  o["host"] = row["host"].as<std::string>();
  o["port"] = row["port"].as<int>();
  o["ssl"] = row["ssl"].as<std::string>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}

// ========== 模板 ==========

void MailService::addTemplate(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  std::string code = js(body, "code");
  Result exist = DbUtil::db()->execSqlSync("SELECT id FROM mail_template WHERE code = ?", code);
  if (!exist.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 模板编码已存在
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO mail_template (code, name, nickname, title, content, account_id, status, remark, create_by, "
      "update_by, create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
      code, js(body, "name"), js(body, "nickname"), js(body, "title"), js(body, "content"),
      static_cast<long>(ji(body, "accountId", 0)), js(body, "status", "0"), js(body, "remark"), userName, userName,
      now, now);
}

void MailService::updateTemplate(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long id = ji(body, "id", 0);
  Result r = DbUtil::db()->execSqlSync("SELECT id FROM mail_template WHERE id = ?", id);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 模板不存在
  DbUtil::db()->execSqlSync(
      "UPDATE mail_template SET code=?, name=?, nickname=?, title=?, content=?, account_id=?, status=?, "
      "update_by=?, update_time=? WHERE id=?",
      js(body, "code"), js(body, "name"), js(body, "nickname"), js(body, "title"), js(body, "content"),
      static_cast<long>(ji(body, "accountId", 0)), js(body, "status", "0"), userName, DbUtil::utcNow(), id);
}

void MailService::deleteTemplate(const std::vector<long>& ids) {
  if (ids.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM mail_template WHERE id IN (" + DbUtil::joinIds(ids) + ")");
}

Json::Value MailService::templateList(const std::string& code, const std::string& status, long skip, long take) {
  std::string where = "1=1";
  if (!code.empty()) where += " AND code LIKE " + DbUtil::quote("%" + code + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM mail_template WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, code, name, nickname, title, content, account_id, status, create_time, create_by, remark "
      "FROM mail_template WHERE " +
      where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["code"] = row["code"].as<std::string>();
    o["name"] = row["name"].as<std::string>();
    o["nickname"] = row["nickname"].as<std::string>();
    o["title"] = row["title"].as<std::string>();
    o["content"] = row["content"].as<std::string>();
    o["accountId"] = row["account_id"].as<long>();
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

Json::Value MailService::findTemplateById(long id) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, code, name, nickname, title, content, account_id, status, create_time, create_by, remark "
      "FROM mail_template WHERE id = ?",
      id);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["code"] = row["code"].as<std::string>();
  o["name"] = row["name"].as<std::string>();
  o["nickname"] = row["nickname"].as<std::string>();
  o["title"] = row["title"].as<std::string>();
  o["content"] = row["content"].as<std::string>();
  o["accountId"] = row["account_id"].as<long>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}

// ========== 日志 ==========

Json::Value MailService::logList(const std::string& toMail, const std::string& sendStatus, long skip, long take) {
  std::string where = "1=1";
  if (!toMail.empty()) where += " AND to_mail LIKE " + DbUtil::quote("%" + toMail + "%");
  if (!sendStatus.empty()) where += " AND send_status = " + DbUtil::quote(sendStatus);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM mail_log WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, account_id, template_id, template_code, to_mail, title, content, send_status, error_msg, "
      "create_time FROM mail_log WHERE " +
      where + " ORDER BY id DESC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["accountId"] = row["account_id"].as<long>();
    o["templateId"] = row["template_id"].as<long>();
    o["templateCode"] = row["template_code"].as<std::string>();
    o["toMail"] = row["to_mail"].as<std::string>();
    o["title"] = row["title"].as<std::string>();
    o["content"] = row["content"].isNull() ? "" : row["content"].as<std::string>();
    o["sendStatus"] = row["send_status"].as<std::string>();
    o["errorMsg"] = row["error_msg"].as<std::string>();
    o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
    rows.append(o);
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}
