#include "modules/infra/FileService.h"

#include <drogon/drogon.h>
#include <drogon/utils/Utilities.h>

#include <ctime>
#include <filesystem>
#include <map>
#include <set>
#include <string>

#include "common/SensitiveUtil.h"
#include "common/DbUtil.h"
#include "modules/infra/FileStorage.h"

namespace fs = std::filesystem;
using drogon::orm::Result;
using drogon::orm::Row;

namespace {
std::string js(const Json::Value& b, const char* k, const std::string& def = "") {
  return b.isMember(k) && !b[k].isNull() ? b[k].asString() : def;
}
std::string strVal(const Row& row, const char* col) { return row[col].isNull() ? "" : row[col].as<std::string>(); }

// 解析 config JSON 列为对象
Json::Value parseConfig(const std::string& raw) {
  Json::Value v;
  Json::Reader reader;
  if (raw.empty() || !reader.parse(raw, v) || !v.isObject()) return Json::Value(Json::objectValue);
  return v;
}

// 序列化 config 对象为 JSON 字符串
std::string dumpConfig(const Json::Value& config) {
  Json::StreamWriterBuilder builder;
  builder["indentation"] = "";
  return Json::writeString(builder, config);
}

// 提取扩展名（含点），复刻 Node path.extname：取 basename 最后一个 '.' 起；无点或以点开头返回 ''
std::string extname(const std::string& name) {
  size_t slash = name.find_last_of("/\\");
  std::string base = slash == std::string::npos ? name : name.substr(slash + 1);
  size_t dot = base.find_last_of('.');
  if (dot == std::string::npos || dot == 0) return "";
  return base.substr(dot);
}

// yyyy/MM/dd（UTC，对齐 NestJS DateTime.now().toFormat + gmdate）
std::string datePrefix() {
  auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
#if defined(_WIN32)
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char buf[16];
  std::strftime(buf, sizeof(buf), "%Y/%m/%d", &tm);
  return buf;
}

// 密钥子键出参打码（accessKey/secretKey/password），endpoint/bucket/host 等仍可见
Json::Value maskConfig(Json::Value config) {
  for (const char* key : {"accessKey", "secretKey", "password"}) {
    if (config.isMember(key) && !config[key].isNull() && !config[key].asString().empty()) config[key] = "******";
  }
  return config;
}

// 更新时密钥子键若打码值(纯 *)或留空，保持原值不覆盖（对齐 NestJS mergeConfigSecrets/isMaskedOrEmpty）
Json::Value mergeConfigSecrets(Json::Value incoming, const Json::Value& existing) {
  for (const char* key : {"accessKey", "secretKey", "password"}) {
    std::string val = incoming.isMember(key) && !incoming[key].isNull() ? incoming[key].asString() : "";
    if (SensitiveUtil::isMaskedOrEmpty(val)) {
      if (existing.isMember(key)) incoming[key] = existing[key];
    }
  }
  return incoming;
}

Json::Value configRow(const Row& row, bool mask) {
  Json::Value config = parseConfig(strVal(row, "config"));
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["name"] = strVal(row, "name");
  o["storage"] = strVal(row, "storage");
  o["config"] = mask ? maskConfig(config) : config;
  o["master"] = strVal(row, "master");
  o["createTime"] = strVal(row, "create_time");
  o["updateTime"] = strVal(row, "update_time");
  o["createBy"] = strVal(row, "create_by");
  o["updateBy"] = strVal(row, "update_by");
  o["remark"] = strVal(row, "remark");
  return o;
}

Json::Value fileRow(const Row& row) {
  Json::Value o(Json::objectValue);
  o["id"] = row["id"].as<long>();
  o["configId"] = row["config_id"].as<long>();
  o["name"] = strVal(row, "name");
  o["path"] = strVal(row, "path");
  o["url"] = strVal(row, "url");
  o["type"] = strVal(row, "type");
  o["size"] = row["size"].as<long>();
  o["createTime"] = strVal(row, "create_time");
  o["updateTime"] = strVal(row, "update_time");
  o["createBy"] = strVal(row, "create_by");
  o["updateBy"] = strVal(row, "update_by");
  o["remark"] = strVal(row, "remark");
  return o;
}
}  // namespace

FileService& FileService::instance() {
  static FileService inst;
  return inst;
}

void FileService::clearMasterCache() {
  std::lock_guard<std::mutex> lock(masterMutex_);
  masterCached_ = false;
  masterCache_ = Json::Value(Json::nullValue);
}

Json::Value FileService::getMasterConfig() {
  {
    std::lock_guard<std::mutex> lock(masterMutex_);
    if (masterCached_ && !masterCache_.isNull()) return masterCache_;
  }
  Result r = DbUtil::db()->execSqlSync("SELECT * FROM file_config WHERE master = '1' LIMIT 1");
  if (r.empty()) throw ApiException("未配置主文件存储，请先在文件配置中设置主配置", 500);
  // 不打码，配置含真实凭据供存储后端使用
  Json::Value cfg = configRow(r[0], false);
  std::lock_guard<std::mutex> lock(masterMutex_);
  masterCache_ = cfg;
  masterCached_ = true;
  return cfg;
}

Json::Value FileService::upload(const UploadFile& file) {
  if (file.content.empty() && file.size == 0) throw ApiException("未接收到上传文件", 500);
  Json::Value config = getMasterConfig();
  auto storage = createStorage(config["storage"].asString(), config["config"]);
  std::string ext = extname(file.originalName);
  std::string storagePath = datePrefix() + "/" + drogon::utils::getUuid() + ext;
  std::string url = storage->upload(storagePath, file.content, file.mime);
  std::string now = DbUtil::utcNow();
  long configId = config["id"].asInt64();
  auto db = DbUtil::db();
  db->execSqlSync(
      "INSERT INTO file (config_id, name, path, url, type, size, create_time, update_time) "
      "VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
      configId, file.originalName, storagePath, url, file.mime, file.size, now, now);
  Result idRow = db->execSqlSync("SELECT LAST_INSERT_ID() AS id");
  long id = idRow[0]["id"].as<long>();
  Json::Value out(Json::objectValue);
  out["id"] = static_cast<Json::Int64>(id);
  out["name"] = file.originalName;
  out["url"] = url;
  out["size"] = static_cast<Json::Int64>(file.size);
  return out;
}

void FileService::getContent(long id, std::string& name, std::string& type, std::string& content) {
  auto db = DbUtil::db();
  Result r = db->execSqlSync("SELECT * FROM file WHERE id = ?", id);
  if (r.empty()) throw ApiException("文件不存在", 500);
  name = strVal(r[0], "name");
  type = strVal(r[0], "type");
  std::string path = strVal(r[0], "path");
  long configId = r[0]["config_id"].as<long>();
  Result cr = db->execSqlSync("SELECT * FROM file_config WHERE id = ?", configId);
  if (cr.empty()) throw ApiException("文件存储配置不存在", 500);
  Json::Value config = configRow(cr[0], false);
  auto storage = createStorage(config["storage"].asString(), config["config"]);
  content = storage->getContent(path);
}

Json::Value FileService::fileList(const std::string& name, long skip, long take) {
  std::string where = "1=1";
  if (!name.empty()) where += " AND name LIKE " + DbUtil::quote("%" + name + "%");
  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM file WHERE " + where);
  long total = cnt[0]["total"].as<long>();
  Json::Value rows(Json::arrayValue);
  if (take > 0) {
    Result r = db->execSqlSync("SELECT * FROM file WHERE " + where + " ORDER BY id DESC LIMIT " +
                               std::to_string(skip) + ", " + std::to_string(take));
    for (const auto& row : r) rows.append(fileRow(row));
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}

void FileService::deleteFile(const std::vector<long>& ids) {
  if (ids.empty()) return;
  auto db = DbUtil::db();
  std::string idList = DbUtil::joinIds(ids);
  Result records = db->execSqlSync("SELECT id, config_id, path FROM file WHERE id IN (" + idList + ")");
  // 收集涉及的配置
  std::set<long> configIds;
  for (const auto& row : records) configIds.insert(row["config_id"].as<long>());
  std::map<long, Json::Value> configMap;
  for (long cid : configIds) {
    Result cr = db->execSqlSync("SELECT * FROM file_config WHERE id = ?", cid);
    if (!cr.empty()) configMap[cid] = configRow(cr[0], false);
  }
  for (const auto& row : records) {
    long cid = row["config_id"].as<long>();
    auto it = configMap.find(cid);
    if (it != configMap.end()) {
      auto storage = createStorage(it->second["storage"].asString(), it->second["config"]);
      storage->remove(strVal(row, "path"));
    }
  }
  db->execSqlSync("DELETE FROM file WHERE id IN (" + idList + ")");
}

void FileService::addConfig(const Json::Value& dto) {
  std::string now = DbUtil::utcNow();
  std::string master = js(dto, "master", "0");
  DbUtil::db()->execSqlSync(
      "INSERT INTO file_config (name, storage, config, master, create_by, update_by, remark, create_time, update_time) "
      "VALUES (?, ?, ?, ?, '', '', '', ?, ?)",
      js(dto, "name"), js(dto, "storage"), dumpConfig(dto["config"]), master, now, now);
  clearMasterCache();
}

void FileService::updateConfig(const Json::Value& dto) {
  long id = dto.isMember("id") && !dto["id"].isNull() ? dto["id"].asInt64() : 0;
  auto db = DbUtil::db();
  Result r = db->execSqlSync("SELECT config FROM file_config WHERE id = ?", id);
  if (r.empty()) throw ApiException("存储配置不存在", 500);
  Json::Value existingConfig = parseConfig(strVal(r[0], "config"));
  // 密钥子键留空/打码值时保持原值，避免把出参打码的 ****** 写回覆盖真实凭据
  Json::Value config = mergeConfigSecrets(dto["config"], existingConfig);
  db->execSqlSync("UPDATE file_config SET name = ?, storage = ?, config = ?, master = ?, update_time = ? WHERE id = ?",
                  js(dto, "name"), js(dto, "storage"), dumpConfig(config), js(dto, "master", "0"), DbUtil::utcNow(), id);
  clearMasterCache();
}

void FileService::setMaster(long id) {
  auto db = DbUtil::db();
  Result r = db->execSqlSync("SELECT id FROM file_config WHERE id = ?", id);
  if (r.empty()) throw ApiException("存储配置不存在", 500);
  std::string now = DbUtil::utcNow();
  // 先把所有 master='1' 降级，再把目标升为主（两条独立 UPDATE，对齐 NestJS）
  db->execSqlSync("UPDATE file_config SET master = '0', update_time = ? WHERE master = '1'", now);
  db->execSqlSync("UPDATE file_config SET master = '1', update_time = ? WHERE id = ?", now, id);
  clearMasterCache();
}

void FileService::deleteConfig(const std::vector<long>& ids) {
  if (!ids.empty()) {
    DbUtil::db()->execSqlSync("DELETE FROM file_config WHERE id IN (" + DbUtil::joinIds(ids) + ")");
  }
  clearMasterCache();
}

Json::Value FileService::configList(const std::string& name, long skip, long take) {
  std::string where = "1=1";
  if (!name.empty()) where += " AND name LIKE " + DbUtil::quote("%" + name + "%");
  auto db = DbUtil::db();
  Result cnt = db->execSqlSync("SELECT COUNT(*) AS total FROM file_config WHERE " + where);
  long total = cnt[0]["total"].as<long>();
  Json::Value rows(Json::arrayValue);
  if (take > 0) {
    Result r = db->execSqlSync("SELECT * FROM file_config WHERE " + where + " ORDER BY create_time ASC LIMIT " +
                               std::to_string(skip) + ", " + std::to_string(take));
    for (const auto& row : r) rows.append(configRow(row, true));  // 出参打码
  }
  Json::Value data(Json::objectValue);
  data["rows"] = rows;
  data["total"] = static_cast<Json::Int64>(total);
  return data;
}
