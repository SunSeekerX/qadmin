// 登录态/权限缓存失效 — 逐字对齐 NestJS sys_redis_keys.ts clearUserSessionCache(Batch)
// 角色/菜单/数据权限/状态变更后失效相关用户登录态，使新权限立即生效
// 删 token/tokens/permissions/role_keys/roles/dept_id/dept_name/name/nick_name + 清在线 session + version 存在则自增

#pragma once

#include <vector>

#include "common/RedisKeys.h"
#include "common/RedisUtil.h"

namespace SessionCache {

inline void setCache(const std::string& key, const std::string& value, int ttl) {
  static const char *script = R"lua(
local ttl = math.max(redis.call('PTTL', KEYS[1]), tonumber(ARGV[2]) * 1000)
return redis.call('SET', KEYS[1], ARGV[1], 'PX', ttl)
)lua";
  RedisUtil::client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; },
      "EVAL %s 1 %s %s %d", script, key.c_str(), value.c_str(), ttl);
}

inline void setOnline(const std::string& key, const std::string& online, const std::string& token, const std::string& value) {
  static const char *script = R"lua(
if redis.call('GET', KEYS[1]) ~= ARGV[1] then return 0 end
local ttl = redis.call('PTTL', KEYS[1])
if ttl <= 0 then return 0 end
redis.call('SET', KEYS[2], ARGV[2], 'PX', ttl)
return 1
)lua";
  RedisUtil::client()->execCommandSync<int>([](const drogon::nosql::RedisResult&) { return 0; },
      "EVAL %s 2 %s %s %s %s", script, key.c_str(), online.c_str(), token.c_str(), value.c_str());
}

inline long slide(long uid, const std::string& sid, const std::string& key, const std::string& token,
                  int version, long idle, long remaining) {
  static const char *script = R"lua(
if redis.call('GET', KEYS[1]) ~= ARGV[1] or redis.call('GET', KEYS[2]) ~= ARGV[2] then return -2 end
local ttl = redis.call('TTL', KEYS[1])
local idle = tonumber(ARGV[3])
local step = idle <= 60 and math.max(1, math.floor(idle / 4)) or math.min(3600, math.max(30, math.floor(idle / 24)))
local target = math.min(idle, tonumber(ARGV[4]))
if ttl <= 0 or ttl > idle - step or ttl >= target then return ttl end
redis.call('EXPIRE', KEYS[1], target)
redis.call('EXPIRE', KEYS[3], target)
for i = 4, #KEYS do
  local old = redis.call('TTL', KEYS[i])
  if old >= 0 and old < target then redis.call('EXPIRE', KEYS[i], target) end
end
return target
)lua";
  return RedisUtil::client()->execCommandSync<long>(
      [](const drogon::nosql::RedisResult& res) { return static_cast<long>(res.asInteger()); },
      "EVAL %s 10 %s %s %s %s %s %s %s %s %s %s %s %d %ld %ld", script,
      key.c_str(), RedisKeys::adminVersion(uid).c_str(), RedisKeys::adminOnlineSession(uid, sid).c_str(),
      RedisKeys::adminName(uid).c_str(), RedisKeys::adminNickName(uid).c_str(), RedisKeys::adminDeptId(uid).c_str(),
      RedisKeys::adminDeptName(uid).c_str(), RedisKeys::adminPermissions(uid).c_str(), RedisKeys::adminRoleKeys(uid).c_str(),
      RedisKeys::adminRoles(uid).c_str(), token.c_str(), version, idle, remaining);
}

inline void revoke(long uid, const std::string& sid, const std::string& token) {
  static const char *script = R"lua(
local removed = redis.call('SREM', KEYS[1], ARGV[1])
if redis.call('GET', KEYS[2]) == ARGV[1] then removed = redis.call('DEL', KEYS[2]) end
if redis.call('GET', KEYS[3]) == ARGV[1] then removed = redis.call('DEL', KEYS[3]) end
if removed > 0 then redis.call('DEL', KEYS[4]) end
return removed
)lua";
  auto online = sid.empty() ? RedisKeys::adminOnline(uid) : RedisKeys::adminOnlineSession(uid, sid);
  RedisUtil::client()->execCommandSync<int>(
      [](const drogon::nosql::RedisResult&) { return 0; }, "EVAL %s 4 %s %s %s %s %s",
      script, RedisKeys::adminTokens(uid).c_str(), RedisKeys::adminToken(uid).c_str(),
      RedisKeys::adminSessionToken(uid, sid).c_str(), online.c_str(), token.c_str());
}

inline void clearSessions(long userId) {
  RedisUtil::del(RedisKeys::adminToken(userId));
  RedisUtil::del(RedisKeys::adminTokens(userId));
  RedisUtil::scanDel(RedisKeys::adminSessionToken(userId, "*"));
  RedisUtil::del(RedisKeys::adminOnline(userId));
  RedisUtil::scanDel(RedisKeys::adminOnlinePattern(userId));
}

// 清单个用户的全部登录态缓存（对齐 clearUserSessionCache）
inline void clearUser(long userId) {
  clearSessions(userId);
  RedisUtil::del(RedisKeys::adminPermissions(userId));
  RedisUtil::del(RedisKeys::adminRoleKeys(userId));
  RedisUtil::del(RedisKeys::adminRoles(userId));
  RedisUtil::del(RedisKeys::adminDeptId(userId));
  RedisUtil::del(RedisKeys::adminDeptName(userId));
  RedisUtil::del(RedisKeys::adminName(userId));
  RedisUtil::del(RedisKeys::adminNickName(userId));
  // version 存在(用户在线)才自增：使所有旧 pv token 在 JwtAuthFilter 处失效
  if (RedisUtil::exists(RedisKeys::adminVersion(userId))) RedisUtil::incr(RedisKeys::adminVersion(userId));
}

// 批量失效（对齐 clearUserSessionCacheBatch）
inline void clearUsers(const std::vector<long>& userIds) {
  for (long userId : userIds) clearUser(userId);
}

}  // namespace SessionCache
