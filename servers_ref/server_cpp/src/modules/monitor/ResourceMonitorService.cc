#include "modules/monitor/ResourceMonitorService.h"

#include <drogon/drogon.h>

#include <algorithm>
#include <ctime>
#include <vector>

#include "common/RedisKeys.h"
#include "common/RedisUtil.h"
#include "common/DbUtil.h"

using drogon::orm::Result;
using drogon::orm::Row;

namespace {
// DB datetime(UTC "YYYY-MM-DD HH:MM:SS") → ISO8601 "YYYY-MM-DDTHH:MM:SSZ"（对齐前端/Go 序列化）
std::string toIso(const std::string& dt) {
  if (dt.empty()) return dt;
  std::string s = dt;
  if (s.size() >= 19) {
    s[10] = 'T';
    return s.substr(0, 19) + "Z";
  }
  return s;
}

std::string fixed2(double v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.2f", v);
  return buf;
}
}  // namespace

void ResourceMonitorService::collectTableSizes() {
  Result r = DbUtil::db()->execSqlSync("SHOW TABLE STATUS");
  std::string now = DbUtil::utcNow();
  // 批量 INSERT（对齐项目批量写入规范，禁循环逐条）
  std::string sql =
      "INSERT INTO sys_table_size_snapshot (snapshot_at, table_name, table_rows, data_size_mb, index_size_mb) VALUES ";
  bool first = true;
  int count = 0;
  for (const auto& row : r) {
    std::string name = row["Name"].isNull() ? "" : row["Name"].as<std::string>();
    if (name.empty()) continue;
    long long rows = row["Rows"].isNull() ? 0 : row["Rows"].as<long long>();
    double dataLen = row["Data_length"].isNull() ? 0 : row["Data_length"].as<double>();
    double indexLen = row["Index_length"].isNull() ? 0 : row["Index_length"].as<double>();
    sql += (first ? "" : ", ") + ("(" + DbUtil::quote(now) + ", " + DbUtil::quote(name) + ", " +
                                  std::to_string(rows) + ", " + DbUtil::quote(fixed2(dataLen / 1024.0 / 1024.0)) +
                                  ", " + DbUtil::quote(fixed2(indexLen / 1024.0 / 1024.0)) + ")");
    first = false;
    ++count;
  }
  if (count > 0) DbUtil::db()->execSqlSync(sql);
  // 清理 30 天前快照
  std::time_t cutoff = std::time(nullptr) - 30 * 86400;
  std::tm tm{};
  gmtime_r(&cutoff, &tm);
  char cutoffBuf[20];
  std::strftime(cutoffBuf, sizeof(cutoffBuf), "%Y-%m-%d %H:%M:%S", &tm);
  DbUtil::db()->execSqlSync("DELETE FROM sys_table_size_snapshot WHERE snapshot_at < " + DbUtil::quote(cutoffBuf));
  std::cout << "[Resource] 采集 " << count << " 张表大小\n";
}

Json::Value ResourceMonitorService::getLatestTableSizes() {
  auto db = DbUtil::db();
  Result maxR = db->execSqlSync("SELECT MAX(snapshot_at) AS maxAt FROM sys_table_size_snapshot");
  if (!maxR.empty() && !maxR[0]["maxAt"].isNull()) {
    std::string maxAt = maxR[0]["maxAt"].as<std::string>();
    Result r = db->execSqlSync(
        "SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows, "
        "data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb FROM sys_table_size_snapshot "
        "WHERE snapshot_at = " +
        DbUtil::quote(maxAt) + " ORDER BY CAST(data_size_mb AS DECIMAL(12,2)) DESC, table_name ASC");
    if (!r.empty()) {
      Json::Value rows(Json::arrayValue);
      for (const auto& row : r) {
        Json::Value o(Json::objectValue);
        o["snapshotAt"] = toIso(row["snapshotAt"].as<std::string>());
        o["tableName"] = row["tableName"].as<std::string>();
        o["tableRows"] = row["tableRows"].as<std::string>();
        o["dataSizeMb"] = row["dataSizeMb"].as<std::string>();
        o["indexSizeMb"] = row["indexSizeMb"].as<std::string>();
        rows.append(o);
      }
      return rows;
    }
  }
  // 回退：实时 information_schema（不带 snapshotAt，对齐 server_php 回退）
  Result tables = db->execSqlSync(
      "SELECT TABLE_NAME AS tableName, DATA_LENGTH AS dataLength, INDEX_LENGTH AS indexLength, "
      "TABLE_ROWS AS tableRows FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() "
      "ORDER BY DATA_LENGTH DESC, TABLE_NAME ASC");
  Json::Value rows(Json::arrayValue);
  for (const auto& row : tables) {
    Json::Value o(Json::objectValue);
    o["tableName"] = row["tableName"].as<std::string>();
    o["tableRows"] = std::to_string(row["tableRows"].isNull() ? 0 : row["tableRows"].as<long long>());
    o["dataSizeMb"] = fixed2((row["dataLength"].isNull() ? 0 : row["dataLength"].as<double>()) / 1024.0 / 1024.0);
    o["indexSizeMb"] = fixed2((row["indexLength"].isNull() ? 0 : row["indexLength"].as<double>()) / 1024.0 / 1024.0);
    rows.append(o);
  }
  return rows;
}

Json::Value ResourceMonitorService::getTableSizeTrend(const std::string& tableName, int days) {
  if (days < 1) days = 7;
  std::time_t cutoff = std::time(nullptr) - static_cast<std::time_t>(days) * 86400;
  std::tm tm{};
  gmtime_r(&cutoff, &tm);
  char buf[20];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
  Result r = DbUtil::db()->execSqlSync(
      "SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows, "
      "data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb FROM sys_table_size_snapshot "
      "WHERE table_name = " +
      DbUtil::quote(tableName) + " AND snapshot_at > " + DbUtil::quote(buf) + " ORDER BY snapshot_at ASC");
  Json::Value rows(Json::arrayValue);
  for (const auto& row : r) {
    Json::Value o(Json::objectValue);
    o["snapshotAt"] = toIso(row["snapshotAt"].as<std::string>());
    o["tableName"] = row["tableName"].as<std::string>();
    o["tableRows"] = row["tableRows"].as<std::string>();
    o["dataSizeMb"] = row["dataSizeMb"].as<std::string>();
    o["indexSizeMb"] = row["indexSizeMb"].as<std::string>();
    rows.append(o);
  }
  return rows;
}

Json::Value ResourceMonitorService::getLatestRedisMemory() {
  auto raw = RedisUtil::lindex(RedisKeys::kRedisMemSnapshot, 0);
  if (!raw || raw->empty()) return Json::Value(Json::nullValue);
  Json::Value out;
  Json::Reader reader;
  if (!reader.parse(*raw, out)) return Json::Value(Json::nullValue);
  return out;
}

Json::Value ResourceMonitorService::getRedisMemoryHistory(int limit) {
  if (limit < 1) limit = 24;
  auto items = RedisUtil::lrange(RedisKeys::kRedisMemSnapshot, 0, limit - 1);
  Json::Value rows(Json::arrayValue);
  Json::Reader reader;
  for (const auto& item : items) {
    Json::Value d;
    if (!reader.parse(item, d)) continue;
    // 仅汇总，不含 topKeys/prefixStats 详情（对齐 NestJS getRedisMemoryHistory）
    Json::Value o(Json::objectValue);
    o["snapshotAt"] = d["snapshotAt"];
    o["totalKeys"] = d["totalKeys"];
    o["usedMemory"] = d["usedMemory"];
    o["usedMemoryHuman"] = d["usedMemoryHuman"];
    o["sampledKeys"] = d["sampledKeys"];
    rows.append(o);
  }
  return rows;
}

void ResourceMonitorService::warmRedisMemorySnapshot() {
  if (getLatestRedisMemory().isNull()) {
    try {
      sampleRedisMemorySnapshot();
    } catch (const std::exception& e) {
      std::cerr << "[Resource] 冷启动采集 redis 内存快照失败: " << e.what() << '\n';
    }
  }
}

void ResourceMonitorService::collectRedisMemory() { sampleRedisMemorySnapshot(); }

Json::Value ResourceMonitorService::sampleRedisMemorySnapshot() {
  // INFO memory 解析 used_memory / used_memory_human
  std::string info = RedisUtil::info("memory");
  long long usedMemory = 0;
  std::string usedMemoryHuman = "0B";
  {
    auto pos = info.find("used_memory:");
    if (pos != std::string::npos) {
      try {
        usedMemory = std::stoll(info.substr(pos + 12));
      } catch (...) {
        usedMemory = 0;
      }
    }
    auto hpos = info.find("used_memory_human:");
    if (hpos != std::string::npos) {
      auto eol = info.find('\n', hpos);
      std::string v = info.substr(hpos + 18, eol == std::string::npos ? std::string::npos : eol - (hpos + 18));
      while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
      if (!v.empty()) usedMemoryHuman = v;
    }
  }
  long long totalKeys = RedisUtil::dbsize();

  // SCAN 采样（最多 kSampleSize）+ 逐键 MEMORY USAGE / TYPE / TTL
  struct KeySize {
    std::string key;
    long bytes;
    std::string type;
    long ttl;
  };
  std::vector<KeySize> keySizes;
  // 前缀聚合
  std::vector<std::pair<std::string, std::pair<long, long long>>> prefixTotals;  // prefix -> {count,totalBytes}
  auto bumpPrefix = [&](const std::string& prefix, long bytes) {
    for (auto& e : prefixTotals)
      if (e.first == prefix) {
        e.second.first++;
        e.second.second += bytes;
        return;
      }
    prefixTotals.emplace_back(prefix, std::make_pair(1L, static_cast<long long>(bytes)));
  };

  std::string cursor = "0";
  do {
    auto step = RedisUtil::scanStep(cursor, "*", 200);
    cursor = step.first;
    for (const auto& key : step.second) {
      if (static_cast<int>(keySizes.size()) >= kSampleSize) break;
      long bytes = RedisUtil::memoryUsage(key);
      keySizes.push_back({key, bytes, RedisUtil::type(key), RedisUtil::ttl(key)});
      // 前缀 = 前 1-2 个冒号分段（对齐 NestJS parts.slice(0,2)）
      std::string prefix = key;
      auto first = key.find(':');
      if (first != std::string::npos) {
        auto second = key.find(':', first + 1);
        prefix = second == std::string::npos ? key.substr(0, first) : key.substr(0, second);
      }
      bumpPrefix(prefix, bytes);
    }
  } while (cursor != "0" && static_cast<int>(keySizes.size()) < kSampleSize);

  int sampledKeys = static_cast<int>(keySizes.size());

  // topKeys：按 bytes 降序取前 kTopN
  std::sort(keySizes.begin(), keySizes.end(), [](const KeySize& a, const KeySize& b) { return a.bytes > b.bytes; });
  Json::Value topKeys(Json::arrayValue);
  for (size_t i = 0; i < keySizes.size() && static_cast<int>(i) < kTopN; ++i) {
    Json::Value o(Json::objectValue);
    o["key"] = keySizes[i].key;
    o["bytes"] = static_cast<Json::Int64>(keySizes[i].bytes);
    o["type"] = keySizes[i].type;
    o["ttl"] = static_cast<Json::Int64>(keySizes[i].ttl);
    topKeys.append(o);
  }

  // prefixStats：按 totalBytes 降序取前 kTopN（NestJS 取前 30，这里对齐 topN）
  std::sort(prefixTotals.begin(), prefixTotals.end(),
            [](const auto& a, const auto& b) { return a.second.second > b.second.second; });
  Json::Value prefixStats(Json::arrayValue);
  for (size_t i = 0; i < prefixTotals.size() && static_cast<int>(i) < 30; ++i) {
    Json::Value o(Json::objectValue);
    o["prefix"] = prefixTotals[i].first;
    o["count"] = static_cast<Json::Int64>(prefixTotals[i].second.first);
    o["totalBytes"] = static_cast<Json::Int64>(prefixTotals[i].second.second);
    prefixStats.append(o);
  }

  // snapshotAt = RFC3339 UTC
  std::time_t now = std::time(nullptr);
  std::tm tm{};
  gmtime_r(&now, &tm);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);

  Json::Value snapshot(Json::objectValue);
  snapshot["snapshotAt"] = std::string(buf);
  snapshot["totalKeys"] = static_cast<Json::Int64>(totalKeys);
  snapshot["usedMemory"] = static_cast<Json::Int64>(usedMemory);
  snapshot["usedMemoryHuman"] = usedMemoryHuman;
  snapshot["sampledKeys"] = sampledKeys;
  snapshot["topKeys"] = topKeys;
  snapshot["prefixStats"] = prefixStats;

  Json::FastWriter writer;
  std::string raw = writer.write(snapshot);
  if (!raw.empty() && raw.back() == '\n') raw.pop_back();
  RedisUtil::lpush(RedisKeys::kRedisMemSnapshot, raw);
  RedisUtil::ltrim(RedisKeys::kRedisMemSnapshot, 0, RedisKeys::kMemSnapshotMax - 1);
  std::cout << "[Resource] Redis 采样 " << sampledKeys << " key\n";
  return snapshot;
}
