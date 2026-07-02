// 登录态/权限缓存失效 — 逐字对齐 NestJS sys_redis_keys.ts clearUserSessionCache(Batch)
// 角色/菜单/数据权限/状态变更后失效相关用户登录态，使新权限立即生效
// 删 token/tokens/permissions/role_keys/roles/dept_id/dept_name/name/nick_name + 清在线 session + version 存在则自增

#pragma once

#include <vector>

#include "common/RedisKeys.h"
#include "common/RedisUtil.h"

namespace SessionCache {

// 清单个用户的全部登录态缓存（对齐 clearUserSessionCache）
inline void clearUser(long userId) {
  RedisUtil::del(RedisKeys::adminToken(userId));
  RedisUtil::del(RedisKeys::adminTokens(userId));
  RedisUtil::del(RedisKeys::adminPermissions(userId));
  RedisUtil::del(RedisKeys::adminRoleKeys(userId));
  RedisUtil::del(RedisKeys::adminRoles(userId));
  RedisUtil::del(RedisKeys::adminDeptId(userId));
  RedisUtil::del(RedisKeys::adminDeptName(userId));
  RedisUtil::del(RedisKeys::adminName(userId));
  RedisUtil::del(RedisKeys::adminNickName(userId));
  // 在线 session：单键 + 通配子键（SCAN 删除，禁 KEYS）
  RedisUtil::del(RedisKeys::adminOnline(userId));
  RedisUtil::scanDel(RedisKeys::adminOnlinePattern(userId));
  // version 存在(用户在线)才自增：使所有旧 pv token 在 JwtAuthFilter 处失效
  if (RedisUtil::exists(RedisKeys::adminVersion(userId))) RedisUtil::incr(RedisKeys::adminVersion(userId));
}

// 批量失效（对齐 clearUserSessionCacheBatch）
inline void clearUsers(const std::vector<long>& userIds) {
  for (long userId : userIds) clearUser(userId);
}

}  // namespace SessionCache
