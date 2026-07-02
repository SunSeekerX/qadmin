#include "modules/system/SmsService.h"

#include <drogon/drogon.h>

#include <regex>

#include "common/I18nCatalog.h"
#include "common/SensitiveUtil.h"
#include "common/DbUtil.h"
#include "modules/system/SmsSender.h"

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

Json::Value SmsService::sendSms(const std::string& mobile, const std::string& templateCode,
                                const Json::Value& params) {
  const std::string lang = Env::get().i18nDefaultLang;
  Result t = DbUtil::db()->execSqlSync(
      "SELECT id, content, api_template_id, channel_id FROM sms_template WHERE code = ? AND status = '0'",
      templateCode);
  if (t.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 短信模板不存在或已停用
  long templateId = t[0]["id"].as<long>();
  long channelId = t[0]["channel_id"].as<long>();
  std::string apiTemplateId = t[0]["api_template_id"].as<std::string>();
  std::string content = render(t[0]["content"].as<std::string>(), params);

  Result c = DbUtil::db()->execSqlSync(
      "SELECT id, signature, code, api_url, api_key, api_secret FROM sms_channel WHERE id = ? AND status = '0'",
      channelId);
  if (c.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 短信渠道不存在或已停用
  SmsChannelRow channel;
  channel.signature = c[0]["signature"].as<std::string>();
  channel.code = c[0]["code"].as<std::string>();
  channel.apiUrl = c[0]["api_url"].as<std::string>();
  channel.apiKey = c[0]["api_key"].as<std::string>();
  channel.apiSecret = c[0]["api_secret"].as<std::string>();

  SmsSendResult result;
  try {
    result = SmsSender::send(channel, mobile, content, apiTemplateId, params);
  } catch (const std::exception& e) {
    std::cerr << "[sms.send] " << e.what() << '\n';
    result = {false, e.what()};
  }

  std::string paramsJson;
  if (params.isObject() && !params.empty()) {
    Json::StreamWriterBuilder b;
    b["indentation"] = "";
    paramsJson = Json::writeString(b, params);
    if (!paramsJson.empty() && paramsJson.back() == '\n') paramsJson.pop_back();
  }
  std::string err = result.error.size() > 512 ? result.error.substr(0, 512) : result.error;
  DbUtil::db()->execSqlSync(
      "INSERT INTO sms_log (channel_id, template_id, template_code, mobile, content, params, send_status, "
      "error_msg, create_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)",
      channelId, templateId, templateCode, mobile, content, paramsJson, result.success ? "1" : "2", err,
      DbUtil::utcNow());

  Json::Value out(Json::objectValue);
  out["success"] = result.success;
  if (!result.success) out["error"] = result.error;
  return out;
}

// ========== 渠道 ==========

void SmsService::addChannel(const Json::Value& body, const std::string& userName) {
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO sms_channel (signature, code, api_url, api_key, api_secret, status, remark, create_by, "
      "update_by, create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
      js(body, "signature"), js(body, "code"), js(body, "apiUrl"), js(body, "apiKey"), js(body, "apiSecret"),
      js(body, "status", "0"), js(body, "remark"), userName, userName, now, now);
}

void SmsService::updateChannel(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long id = ji(body, "id", 0);
  Result r = DbUtil::db()->execSqlSync("SELECT api_key, api_secret FROM sms_channel WHERE id = ?", id);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 渠道不存在
  // 出参已打码：留空或回传打码值时保持原密钥不覆盖
  std::string apiKey = js(body, "apiKey");
  std::string apiSecret = js(body, "apiSecret");
  if (SensitiveUtil::isMaskedOrEmpty(apiKey)) apiKey = r[0]["api_key"].as<std::string>();
  if (SensitiveUtil::isMaskedOrEmpty(apiSecret)) apiSecret = r[0]["api_secret"].as<std::string>();
  DbUtil::db()->execSqlSync(
      "UPDATE sms_channel SET signature=?, code=?, api_url=?, api_key=?, api_secret=?, status=?, update_by=?, "
      "update_time=? WHERE id=?",
      js(body, "signature"), js(body, "code"), js(body, "apiUrl"), apiKey, apiSecret, js(body, "status", "0"),
      userName, DbUtil::utcNow(), id);
}

void SmsService::deleteChannel(const std::vector<long>& ids) {
  if (ids.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM sms_channel WHERE id IN (" + DbUtil::joinIds(ids) + ")");
}

Json::Value SmsService::channelList(const std::string& signature, const std::string& status, long skip, long take) {
  std::string where = "1=1";
  if (!signature.empty()) where += " AND signature LIKE " + DbUtil::quote("%" + signature + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sms_channel WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, signature, code, api_url, api_key, api_secret, status, create_time, create_by, remark "
      "FROM sms_channel WHERE " +
      where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["signature"] = row["signature"].as<std::string>();
    o["code"] = row["code"].as<std::string>();
    o["apiUrl"] = row["api_url"].as<std::string>();
    // 敏感字段出参打码
    o["apiKey"] = SensitiveUtil::maskPassword(row["api_key"].as<std::string>());
    o["apiSecret"] = SensitiveUtil::maskPassword(row["api_secret"].as<std::string>());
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

Json::Value SmsService::channelEnabledList() {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, signature, code FROM sms_channel WHERE status = '0' ORDER BY create_time ASC");
  Json::Value arr(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["signature"] = row["signature"].as<std::string>();
    o["code"] = row["code"].as<std::string>();
    arr.append(o);
  }
  return arr;
}

Json::Value SmsService::findChannelById(long id) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, signature, code, api_url, api_key, api_secret, status, create_time, create_by, remark "
      "FROM sms_channel WHERE id = ?",
      id);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["signature"] = row["signature"].as<std::string>();
  o["code"] = row["code"].as<std::string>();
  o["apiUrl"] = row["api_url"].as<std::string>();
  o["apiKey"] = SensitiveUtil::maskPassword(row["api_key"].as<std::string>());
  o["apiSecret"] = SensitiveUtil::maskPassword(row["api_secret"].as<std::string>());
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}

// ========== 模板 ==========

void SmsService::addTemplate(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  std::string code = js(body, "code");
  Result exist = DbUtil::db()->execSqlSync("SELECT id FROM sms_template WHERE code = ?", code);
  if (!exist.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 模板编码已存在
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO sms_template (code, name, content, api_template_id, channel_id, status, remark, create_by, "
      "update_by, create_time, update_time) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
      code, js(body, "name"), js(body, "content"), js(body, "apiTemplateId"), ji(body, "channelId", 0),
      js(body, "status", "0"), js(body, "remark"), userName, userName, now, now);
}

void SmsService::updateTemplate(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long id = ji(body, "id", 0);
  Result r = DbUtil::db()->execSqlSync("SELECT id FROM sms_template WHERE id = ?", id);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 模板不存在
  DbUtil::db()->execSqlSync(
      "UPDATE sms_template SET code=?, name=?, content=?, api_template_id=?, channel_id=?, status=?, update_by=?, "
      "update_time=? WHERE id=?",
      js(body, "code"), js(body, "name"), js(body, "content"), js(body, "apiTemplateId"), ji(body, "channelId", 0),
      js(body, "status", "0"), userName, DbUtil::utcNow(), id);
}

void SmsService::deleteTemplate(const std::vector<long>& ids) {
  if (ids.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM sms_template WHERE id IN (" + DbUtil::joinIds(ids) + ")");
}

Json::Value SmsService::templateList(const std::string& code, const std::string& status, long skip, long take) {
  std::string where = "1=1";
  if (!code.empty()) where += " AND code LIKE " + DbUtil::quote("%" + code + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sms_template WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, code, name, content, api_template_id, channel_id, status, create_time, create_by, remark "
      "FROM sms_template WHERE " +
      where + " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["code"] = row["code"].as<std::string>();
    o["name"] = row["name"].as<std::string>();
    o["content"] = row["content"].as<std::string>();
    o["apiTemplateId"] = row["api_template_id"].as<std::string>();
    o["channelId"] = row["channel_id"].as<long>();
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

Json::Value SmsService::findTemplateById(long id) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, code, name, content, api_template_id, channel_id, status, create_time, create_by, remark "
      "FROM sms_template WHERE id = ?",
      id);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["code"] = row["code"].as<std::string>();
  o["name"] = row["name"].as<std::string>();
  o["content"] = row["content"].as<std::string>();
  o["apiTemplateId"] = row["api_template_id"].as<std::string>();
  o["channelId"] = row["channel_id"].as<long>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}

// ========== 日志 ==========

Json::Value SmsService::logList(const std::string& mobile, const std::string& sendStatus, long skip, long take) {
  std::string where = "1=1";
  if (!mobile.empty()) where += " AND mobile LIKE " + DbUtil::quote("%" + mobile + "%");
  if (!sendStatus.empty()) where += " AND send_status = " + DbUtil::quote(sendStatus);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sms_log WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, channel_id, template_id, template_code, mobile, content, params, send_status, error_msg, "
      "create_time FROM sms_log WHERE " +
      where + " ORDER BY id DESC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["channelId"] = row["channel_id"].as<long>();
    o["templateId"] = row["template_id"].as<long>();
    o["templateCode"] = row["template_code"].as<std::string>();
    o["mobile"] = row["mobile"].as<std::string>();
    o["content"] = row["content"].isNull() ? "" : row["content"].as<std::string>();
    o["params"] = row["params"].isNull() ? "" : row["params"].as<std::string>();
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
