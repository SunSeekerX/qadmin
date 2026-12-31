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
        Redis::del(...RedisKeys::adminProfile($userId));
        self::clearUserSessions($userId);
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

    public static function clearUserSessions($userId): void
    {
        Redis::del(RedisKeys::adminToken($userId), RedisKeys::adminTokens($userId), RedisKeys::adminOnline($userId));
        foreach ([RedisKeys::adminSessionToken($userId, '*'), RedisKeys::adminOnlinePattern($userId)] as $pattern) {
            $cursor = '0';
            do {
                [$cursor, $keys] = Redis::scan($cursor, ['MATCH' => $pattern, 'COUNT' => 50]);
                if ($keys) {
                    Redis::del(...$keys);
                }
            } while ((string) $cursor !== '0');
        }
    }

    public static function revoke($userId, string $sid, string $token): void
    {
        $keys = [RedisKeys::adminTokens($userId), RedisKeys::adminToken($userId)];
        if ($sid !== '') {
            $keys[] = RedisKeys::adminOnlineSession($userId, $sid);
            $keys[] = RedisKeys::adminSessionToken($userId, $sid);
        } else {
            $keys[] = RedisKeys::adminOnline($userId);
        }
        $script = <<<'LUA'
local removed = redis.call('SREM', KEYS[1], ARGV[1])
if redis.call('GET', KEYS[2]) == ARGV[1] then removed = redis.call('DEL', KEYS[2]) end
if KEYS[4] and redis.call('GET', KEYS[4]) == ARGV[1] then removed = redis.call('DEL', KEYS[4]) end
if removed > 0 then redis.call('DEL', KEYS[3]) end
return removed
LUA;
        Redis::eval($script, count($keys), ...[...$keys, $token]);
    }
}
