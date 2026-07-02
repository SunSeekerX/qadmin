#include "modules/system/SensitiveWordService.h"

#include <drogon/drogon.h>

#include <set>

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

SensitiveWordService& SensitiveWordService::instance() {
  static SensitiveWordService inst;
  return inst;
}

// UTF-8 切码点：按首字节前导位判断字节长度
std::vector<std::string> SensitiveWordService::toChars(const std::string& text) {
  std::vector<std::string> chars;
  size_t i = 0;
  while (i < text.size()) {
    unsigned char c = static_cast<unsigned char>(text[i]);
    size_t len = 1;
    if ((c & 0x80) == 0x00) len = 1;
    else if ((c & 0xE0) == 0xC0) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0) len = 4;
    if (i + len > text.size()) len = 1;  // 截断容错
    chars.push_back(text.substr(i, len));
    i += len;
  }
  return chars;
}

void SensitiveWordService::reload() {
  auto newRoot = std::make_unique<TrieNode>();
  Result r = DbUtil::db()->execSqlSync("SELECT word FROM sensitive_word WHERE status = '0'");
  for (const auto& row : r) {
    std::string word = row["word"].as<std::string>();
    if (word.empty()) continue;
    TrieNode* node = newRoot.get();
    for (const auto& ch : toChars(word)) {
      auto it = node->children.find(ch);
      if (it == node->children.end()) {
        auto child = std::make_unique<TrieNode>();
        TrieNode* ptr = child.get();
        node->children.emplace(ch, std::move(child));
        node = ptr;
      } else {
        node = it->second.get();
      }
    }
    node->end = true;
  }
  root_ = std::move(newRoot);
}

std::vector<std::string> SensitiveWordService::validate(const std::string& text) {
  std::vector<std::string> found;
  if (text.empty() || !root_) return found;
  auto chars = toChars(text);
  std::set<std::string> seen;
  for (size_t i = 0; i < chars.size(); ++i) {
    TrieNode* node = root_.get();
    std::string acc;
    for (size_t j = i; j < chars.size(); ++j) {
      auto it = node->children.find(chars[j]);
      if (it == node->children.end()) break;
      node = it->second.get();
      acc += chars[j];
      if (node->end && seen.insert(acc).second) found.push_back(acc);
    }
  }
  return found;
}

std::string SensitiveWordService::replace(const std::string& text, char maskChar) {
  if (text.empty() || !root_) return text;
  auto chars = toChars(text);
  std::vector<bool> masked(chars.size(), false);
  for (size_t i = 0; i < chars.size(); ++i) {
    TrieNode* node = root_.get();
    long lastEnd = -1;
    for (size_t j = i; j < chars.size(); ++j) {
      auto it = node->children.find(chars[j]);
      if (it == node->children.end()) break;
      node = it->second.get();
      if (node->end) lastEnd = static_cast<long>(j) + 1;
    }
    for (long k = static_cast<long>(i); k < lastEnd; ++k) masked[k] = true;
  }
  std::string out;
  for (size_t i = 0; i < chars.size(); ++i) out += masked[i] ? std::string(1, maskChar) : chars[i];
  return out;
}

void SensitiveWordService::add(const Json::Value& body, const std::string& userName) {
  std::string now = DbUtil::utcNow();
  DbUtil::db()->execSqlSync(
      "INSERT INTO sensitive_word (word, status, remark, create_by, update_by, create_time, update_time) "
      "VALUES (?, ?, ?, ?, ?, ?, ?)",
      js(body, "word"), js(body, "status", "0"), js(body, "remark"), userName, userName, now, now);
  reload();
}

void SensitiveWordService::update(const Json::Value& body, const std::string& userName) {
  const std::string lang = Env::get().i18nDefaultLang;
  long id = ji(body, "id", 0);
  Result r = DbUtil::db()->execSqlSync("SELECT id FROM sensitive_word WHERE id = ?", id);
  if (r.empty()) throw ApiException(I18n::t("common.fail", lang), 500);  // 敏感词不存在
  DbUtil::db()->execSqlSync("UPDATE sensitive_word SET word=?, status=?, update_by=?, update_time=? WHERE id=?",
                            js(body, "word"), js(body, "status", "0"), userName, DbUtil::utcNow(), id);
  reload();
}

void SensitiveWordService::remove(const std::vector<long>& ids) {
  if (ids.empty()) return;
  DbUtil::db()->execSqlSync("DELETE FROM sensitive_word WHERE id IN (" + DbUtil::joinIds(ids) + ")");
  reload();
}

Json::Value SensitiveWordService::list(const std::string& word, const std::string& status, long skip, long take) {
  std::string where = "1=1";
  if (!word.empty()) where += " AND word LIKE " + DbUtil::quote("%" + word + "%");
  if (!status.empty()) where += " AND status = " + DbUtil::quote(status);

  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM sensitive_word WHERE " + where);
  long total = cnt[0]["total"].as<long>();

  std::string sql =
      "SELECT id, word, status, create_time, create_by, remark FROM sensitive_word WHERE " + where +
      " ORDER BY create_time ASC";
  if (take > 0) sql += " LIMIT " + std::to_string(skip) + ", " + std::to_string(take);
  Result r = db->execSqlSync(sql);
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["id"] = row["id"].as<long>();
    o["word"] = row["word"].as<std::string>();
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

Json::Value SensitiveWordService::findById(long id) {
  Result r = DbUtil::db()->execSqlSync(
      "SELECT id, word, status, create_time, create_by, remark FROM sensitive_word WHERE id = ?", id);
  if (r.empty()) return Json::Value(Json::nullValue);
  const Row& row = r[0];
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["word"] = row["word"].as<std::string>();
  o["status"] = row["status"].as<std::string>();
  o["createTime"] = row["create_time"].isNull() ? "" : row["create_time"].as<std::string>();
  o["createBy"] = row["create_by"].as<std::string>();
  o["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
  return o;
}
