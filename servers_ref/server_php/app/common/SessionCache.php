<?php

namespace app\common;

use support\Redis;

// 失效用户登录态缓存，逐字对齐 NestJS sys_redis_keys.ts clearUserSessionCache / clearUserSessionCacheBatch
// 角色/菜单/数据权限/用户角色变更后调用，防旧权限随会话 TTL 继续生效（跨端契约：与 NestJS/Go/Rust 一致）
class SessionCache
{
    // 失效某用户全部登录态缓存(token/权限/角色/资料/在线态)并自增版本号，使存量 JWT 在 validateToken 处失效
    public static function clearUserSessionCache($userId): void
    {
        Redis::del(
            RedisKeys::adminToken($userId),
            RedisKeys::adminTokens($userId),
            RedisKeys::adminPermissions($userId),
            RedisKeys::adminRoleKeys($userId),
            RedisKeys::adminRoles($userId),
            RedisKeys::adminDeptId($userId),
            RedisKeys::adminDeptName($userId),
            RedisKeys::adminName($userId),
            RedisKeys::adminNickName($userId)
        );
        self::clearUserOnlineSessions($userId);
        // 版本号存在(用户在线)才自增：incr 使所有旧 pv 的 token 在 validateToken 处失效；离线用户无需处理
        if (Redis::exists(RedisKeys::adminVersion($userId))) {
            Redis::incr(RedisKeys::adminVersion($userId));
        }
    }

    // 批量失效（角色/菜单变更通常影响多个用户）
    public static function clearUserSessionCacheBatch(array $userIds): void
    {
        foreach ($userIds as $userId) {
            self::clearUserSessionCache($userId);
        }
    }

    // 清某用户所有 online session key（兼容旧单键 + 新 session 粒度）
    private static function clearUserOnlineSessions($userId): void
    {
        Redis::del(RedisKeys::adminOnline($userId));
        $cursor = '0';
        do {
            [$cursor, $keys] = Redis::scan($cursor, ['MATCH' => RedisKeys::adminOnlinePattern($userId), 'COUNT' => 50]);
            if ($keys) {
                Redis::del(...$keys);
            }
        } while ((string) $cursor !== '0');
    }
}
