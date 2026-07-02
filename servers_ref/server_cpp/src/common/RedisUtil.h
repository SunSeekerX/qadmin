// Drogon 自带 Redis client 的薄封装（同步调用，登录切片热路径短、同步够用）
// 默认 Redis 可靠不失败，不写补偿/重试（对齐项目规则）

#pragma once

#include <drogon/drogon.h>
#include <drogon/nosql/RedisClient.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace RedisUtil {

inline drogon::nosql::RedisClientPtr client() { return drogon::app().getRedisClient(); }

// GET，缺失返回 nullopt
inline std::optional<std::string> get(const std::string& key) {
  auto r = client()->execCommandSync<std::optional<std::string>>(
      [](const drogon::nosql::RedisResult& res) -> std::optional<std::string> {
        if (res.type() == drogon::nosql::RedisResultType::kNil) return std::nullopt;
        return res.asString();
      },
      "GET %s", key.c_str());
  return r;
}

// SET key value EX ttl
inline void setEx(const std::string& key, const std::string& value, int ttlSec) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; },
                                 "SET %s %s EX %d", key.c_str(), value.c_str(), ttlSec);
}

// SET key value（无 TTL，配置/字典缓存回填用，对齐 NestJS redis.set 无过期）
inline void set(const std::string& key, const std::string& value) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "SET %s %s",
                                 key.c_str(), value.c_str());
}

// PUBLISH channel message（配置变更广播，对齐 NestJS redis.publish）
inline void publish(const std::string& channel, const std::string& message) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "PUBLISH %s %s",
                                 channel.c_str(), message.c_str());
}

// DEL key
inline void del(const std::string& key) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "DEL %s", key.c_str());
}

// INCR key
inline long incr(const std::string& key) {
  return client()->execCommandSync<long>(
      [](const drogon::nosql::RedisResult& res) { return res.asInteger(); }, "INCR %s", key.c_str());
}

// DECR key
inline long decr(const std::string& key) {
  return client()->execCommandSync<long>(
      [](const drogon::nosql::RedisResult& res) { return res.asInteger(); }, "DECR %s", key.c_str());
}

// EXPIRE key ttl
inline void expire(const std::string& key, int ttlSec) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "EXPIRE %s %d",
                                 key.c_str(), ttlSec);
}

// SADD key member
inline void sadd(const std::string& key, const std::string& member) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "SADD %s %s",
                                 key.c_str(), member.c_str());
}

// SREM key member，返回移除数量
inline long srem(const std::string& key, const std::string& member) {
  return client()->execCommandSync<long>(
      [](const drogon::nosql::RedisResult& res) { return res.asInteger(); }, "SREM %s %s", key.c_str(),
      member.c_str());
}

// SISMEMBER key member
inline bool sismember(const std::string& key, const std::string& member) {
  return client()->execCommandSync<bool>(
             [](const drogon::nosql::RedisResult& res) { return res.asInteger() == 1; }, "SISMEMBER %s %s",
             key.c_str(), member.c_str());
}

// HSET key field value
inline void hset(const std::string& key, const std::string& field, const std::string& value) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "HSET %s %s %s",
                                 key.c_str(), field.c_str(), value.c_str());
}

// HSETNX key field value（seed-if-absent，不覆盖已有 field）
inline void hsetnx(const std::string& key, const std::string& field, const std::string& value) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "HSETNX %s %s %s",
                                 key.c_str(), field.c_str(), value.c_str());
}

// HGET key field，缺失返回 nullopt
inline std::optional<std::string> hget(const std::string& key, const std::string& field) {
  return client()->execCommandSync<std::optional<std::string>>(
      [](const drogon::nosql::RedisResult& res) -> std::optional<std::string> {
        if (res.type() == drogon::nosql::RedisResultType::kNil) return std::nullopt;
        return res.asString();
      },
      "HGET %s %s", key.c_str(), field.c_str());
}

// SETNX key value（seed-if-absent 版本号，不覆盖已有值）
inline void setnx(const std::string& key, const std::string& value) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "SETNX %s %s",
                                 key.c_str(), value.c_str());
}

// PSET：SET key value PX ms（worker 心跳用）
inline void setPx(const std::string& key, const std::string& value, int ms) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "SET %s %s PX %d",
                                 key.c_str(), value.c_str(), ms);
}

// EXISTS key
inline bool exists(const std::string& key) {
  return client()->execCommandSync<bool>(
      [](const drogon::nosql::RedisResult& res) { return res.asInteger() == 1; }, "EXISTS %s", key.c_str());
}

// SCAN 游标收集匹配 pattern 的所有 key（禁用 KEYS，对齐项目规则）；在线列表聚合用
inline std::vector<std::string> scanKeys(const std::string& pattern) {
  std::vector<std::string> keys;
  std::string cursor = "0";
  do {
    auto reply = client()->execCommandSync<std::pair<std::string, std::vector<std::string>>>(
        [](const drogon::nosql::RedisResult& res) {
          std::pair<std::string, std::vector<std::string>> out;
          auto arr = res.asArray();
          out.first = arr[0].asString();
          for (const auto& k : arr[1].asArray()) out.second.push_back(k.asString());
          return out;
        },
        "SCAN %s MATCH %s COUNT 100", cursor.c_str(), pattern.c_str());
    cursor = reply.first;
    for (const auto& k : reply.second) keys.push_back(k);
  } while (cursor != "0");
  return keys;
}

// HGETALL key → field→value map（worker 注册表聚合用）
inline std::vector<std::pair<std::string, std::string>> hgetall(const std::string& key) {
  return client()->execCommandSync<std::vector<std::pair<std::string, std::string>>>(
      [](const drogon::nosql::RedisResult& res) {
        std::vector<std::pair<std::string, std::string>> out;
        auto arr = res.asArray();
        for (size_t i = 0; i + 1 < arr.size(); i += 2) out.emplace_back(arr[i].asString(), arr[i + 1].asString());
        return out;
      },
      "HGETALL %s", key.c_str());
}

// HDEL key field（worker 注册项惰性清理用）
inline void hdel(const std::string& key, const std::string& field) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "HDEL %s %s", key.c_str(),
                                 field.c_str());
}

// SET key value PX ms NX，成功返回 true（cron 分钟桶锁；不释放靠 TTL 过期）
inline bool setNxPx(const std::string& key, const std::string& value, long ms) {
  return client()->execCommandSync<bool>(
      [](const drogon::nosql::RedisResult& res) { return res.type() != drogon::nosql::RedisResultType::kNil; },
      "SET %s %s PX %lld NX", key.c_str(), value.c_str(), static_cast<long long>(ms));
}

// compare-and-del：值等于 expected 才删（释放自己持有的锁，对齐 DistributedLockService.release）
inline bool delIfEq(const std::string& key, const std::string& expected) {
  return client()->execCommandSync<bool>(
             [](const drogon::nosql::RedisResult& res) { return res.asInteger() == 1; }, "EVAL %s 1 %s %s",
             "if redis.call('GET', KEYS[1]) == ARGV[1] then return redis.call('DEL', KEYS[1]) else return 0 end",
             key.c_str(), expected.c_str());
}

// SCAN 游标删除匹配 pattern 的所有 key（禁用 KEYS，对齐项目规则）；在线 session 通配清理用
inline void scanDel(const std::string& pattern) {
  std::string cursor = "0";
  do {
    auto reply = client()->execCommandSync<std::pair<std::string, std::vector<std::string>>>(
        [](const drogon::nosql::RedisResult& res) {
          std::pair<std::string, std::vector<std::string>> out;
          auto arr = res.asArray();
          out.first = arr[0].asString();
          for (const auto& k : arr[1].asArray()) out.second.push_back(k.asString());
          return out;
        },
        "SCAN %s MATCH %s COUNT 100", cursor.c_str(), pattern.c_str());
    cursor = reply.first;
    for (const auto& k : reply.second) del(k);
  } while (cursor != "0");
}

// key 类型（GET/HGETALL/SMEMBERS/LRANGE 分支前判定）；缺失返回 "none"
inline std::string type(const std::string& key) {
  return client()->execCommandSync<std::string>(
      [](const drogon::nosql::RedisResult& res) { return res.asString(); }, "TYPE %s", key.c_str());
}

// SMEMBERS key → 成员数组
inline std::vector<std::string> smembers(const std::string& key) {
  return client()->execCommandSync<std::vector<std::string>>(
      [](const drogon::nosql::RedisResult& res) {
        std::vector<std::string> out;
        for (const auto& v : res.asArray()) out.push_back(v.asString());
        return out;
      },
      "SMEMBERS %s", key.c_str());
}

// LRANGE key start stop → 元素数组
inline std::vector<std::string> lrange(const std::string& key, long start, long stop) {
  return client()->execCommandSync<std::vector<std::string>>(
      [](const drogon::nosql::RedisResult& res) {
        std::vector<std::string> out;
        for (const auto& v : res.asArray()) out.push_back(v.asString());
        return out;
      },
      "LRANGE %s %lld %lld", key.c_str(), static_cast<long long>(start), static_cast<long long>(stop));
}

// LINDEX key idx，缺失返回 nullopt
inline std::optional<std::string> lindex(const std::string& key, long idx) {
  return client()->execCommandSync<std::optional<std::string>>(
      [](const drogon::nosql::RedisResult& res) -> std::optional<std::string> {
        if (res.type() == drogon::nosql::RedisResultType::kNil) return std::nullopt;
        return res.asString();
      },
      "LINDEX %s %lld", key.c_str(), static_cast<long long>(idx));
}

// LPUSH key value（资源内存快照写入）
inline void lpush(const std::string& key, const std::string& value) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "LPUSH %s %s", key.c_str(),
                                 value.c_str());
}

// LTRIM key start stop（保留窗口，资源快照裁剪）
inline void ltrim(const std::string& key, long start, long stop) {
  client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; }, "LTRIM %s %lld %lld",
                                 key.c_str(), static_cast<long long>(start), static_cast<long long>(stop));
}

// DBSIZE（缓存/资源监控仪表盘）
inline long dbsize() {
  return client()->execCommandSync<long>([](const drogon::nosql::RedisResult& res) { return res.asInteger(); },
                                         "DBSIZE");
}

// TTL key（-1 永不过期 / -2 不存在，原样返回，对齐资源快照口径）
inline long ttl(const std::string& key) {
  return client()->execCommandSync<long>([](const drogon::nosql::RedisResult& res) { return res.asInteger(); },
                                         "TTL %s", key.c_str());
}

// MEMORY USAGE key（单键字节占用，失败回退 0）
inline long memoryUsage(const std::string& key) {
  return client()->execCommandSync<long>(
      [](const drogon::nosql::RedisResult& res) {
        return res.type() == drogon::nosql::RedisResultType::kNil ? 0 : res.asInteger();
      },
      "MEMORY USAGE %s", key.c_str());
}

// INFO（可选 section）原始文本（缓存/dashboard 解析用）
inline std::string info(const std::string& section = "") {
  if (section.empty())
    return client()->execCommandSync<std::string>(
        [](const drogon::nosql::RedisResult& res) { return res.asString(); }, "INFO");
  return client()->execCommandSync<std::string>(
      [](const drogon::nosql::RedisResult& res) { return res.asString(); }, "INFO %s", section.c_str());
}

// SCAN 单步：游标 + MATCH + COUNT，返回 {下一游标, keys}（资源采样按上限分批，不一次扫全库）
inline std::pair<std::string, std::vector<std::string>> scanStep(const std::string& cursor, const std::string& match,
                                                                 int count) {
  return client()->execCommandSync<std::pair<std::string, std::vector<std::string>>>(
      [](const drogon::nosql::RedisResult& res) {
        std::pair<std::string, std::vector<std::string>> out;
        auto arr = res.asArray();
        out.first = arr[0].asString();
        for (const auto& k : arr[1].asArray()) out.second.push_back(k.asString());
        return out;
      },
      "SCAN %s MATCH %s COUNT %d", cursor.c_str(), match.c_str(), count);
}

// SLOWLOG GET count → [{id,timestamp,durationUs,command}]（诊断报告用，失败由调用方 catch）
// 每项 [id, timestamp, durationUs, [args...], ...]
inline std::vector<std::array<std::string, 4>> slowLog(int count) {
  return client()->execCommandSync<std::vector<std::array<std::string, 4>>>(
      [](const drogon::nosql::RedisResult& res) {
        std::vector<std::array<std::string, 4>> out;
        for (const auto& entry : res.asArray()) {
          auto fields = entry.asArray();
          if (fields.size() < 4) continue;
          std::string command;
          for (const auto& a : fields[3].asArray()) command += (command.empty() ? "" : " ") + a.asString();
          out.push_back({fields[0].asString(), fields[1].asString(), fields[2].asString(), command});
        }
        return out;
      },
      "SLOWLOG GET %d", count);
}

// 原子版本号初始化：SET NX + GET，返回当前版本（首登=1，已存在读回不覆盖）
// 等价 NestJS: EVAL "redis.call('SET',KEYS[1],ARGV[1],'NX'); return redis.call('GET',KEYS[1])" 1 key 1
inline int initVersion(const std::string& key) {
  return client()->execCommandSync<int>(
      [](const drogon::nosql::RedisResult& res) { return std::stoi(res.asString()); },
      "EVAL %s 1 %s 1", "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])",
      key.c_str());
}

}  // namespace RedisUtil
