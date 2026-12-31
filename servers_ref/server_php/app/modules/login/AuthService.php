<?php

namespace app\modules\login;

use support\Db;
use support\Redis;
use app\common\RedisKeys;
use app\common\Env;
use app\modules\system\i18n\BizErrors;

// 鉴权服务：token 校验 + 真实租户回绑，对齐 NestJS validateToken / server_py auth_service.validate_token
class AuthService
{
    private const SLIDE_SESSION = <<<'LUA'
if redis.call('GET', KEYS[1]) ~= ARGV[1] or redis.call('GET', KEYS[2]) ~= ARGV[2] then return -2 end
local ttl = redis.call('TTL', KEYS[1])
local target = tonumber(ARGV[3])
if ttl <= 0 or ttl >= target then return ttl end
redis.call('EXPIRE', KEYS[1], target)
redis.call('EXPIRE', KEYS[3], target)
for i = 4, #KEYS do
  local life = redis.call('TTL', KEYS[i])
  if life >= 0 and life < target then redis.call('EXPIRE', KEYS[i], target) end
end
return target
LUA;

    public static function validateToken(array $claims, string $token): array
    {
        $userId = (int) $claims['userId'];
        $pv = (int) $claims['pv'];
        $idle = (int) ($claims['idle'] ?? 0);
        $sid = $claims['sid'] ?? '';
        $maximum = (int) ($claims['exp'] ?? 0);
        if (!$maximum || !empty($claims['type'])) {
            throw BizErrors::bizError('SESSION_EXPIRED');
        }
        $key = RedisKeys::adminToken($userId);
        if (Redis::get($key) !== $token) {
            $key = $idle > 0 ? RedisKeys::adminSessionToken($userId, $sid) : RedisKeys::adminTokens($userId);
            $valid = $idle > 0 ? Redis::get($key) === $token : Redis::sismember($key, $token);
            if (!$valid) {
                throw BizErrors::bizError('SESSION_EXPIRED');
            }
        }
        $ttl = (int) Redis::ttl($key);
        if ($ttl === -2) {
            throw BizErrors::bizError('SESSION_EXPIRED');
        }
        $version = RedisKeys::adminVersion($userId);
        if (Redis::get($version) !== (string) $pv) {
            throw BizErrors::bizError('USER_INFO_CHANGED');
        }
        // 每请求 DB 复核：停用/删除的用户即便持有有效 token 也立即拒绝
        $row = Db::table('sys_user')->where('user_id', $userId)->first();
        if (!$row || ($row->del_flag ?? '2') !== '0') {
            throw BizErrors::bizError('USER_NOT_EXIST');
        }
        if (($row->status ?? '1') !== '0') {
            throw BizErrors::bizError('USER_DISABLED');
        }
        $rowTenant = (int) ($row->tenant_id ?? 0);
        if (Env::tenantEnable() && $rowTenant !== (int) ($claims['tenantId'] ?? 0)) {
            throw BizErrors::bizError('TENANT_CHANGED');
        }
        $now = time();
        if ($now >= $maximum) {
            throw BizErrors::bizError('SESSION_EXPIRED');
        }
        $step = $idle <= 60 ? max(1, intdiv($idle, 4)) : min(3600, max(30, intdiv($idle, 24)));
        $target = min($idle, $maximum - $now);
        if ($ttl > 0 && $ttl < $target && $ttl <= $idle - $step) {
            $keys = [$key, $version, RedisKeys::adminOnlineSession($userId, $sid), ...RedisKeys::adminProfile($userId)];
            $ttl = (int) Redis::eval(self::SLIDE_SESSION, count($keys), ...[...$keys, $token, $pv, $target]);
            if ($ttl < 0) {
                throw BizErrors::bizError('SESSION_EXPIRED');
            }
        }
        $expires = $ttl >= 0 ? min($maximum, $now + $ttl) : $maximum;
        return [$rowTenant, ['idleExpireAt' => $expires * 1000, 'maxExpireAt' => $maximum * 1000]];
    }

    // 登录失败计数（按 IP，>=3 次需验证码），对齐 NestJS LocalStrategy
    public static function loginAttempts(string $ip): int
    {
        return (int) (Redis::get(RedisKeys::adminLoginAttempts($ip)) ?: 0);
    }

    public static function resetLoginAttempts(string $ip): void
    {
        Redis::del(RedisKeys::adminLoginAttempts($ip));
    }

    public static function incrementLoginAttempts(string $ip): void
    {
        $key = RedisKeys::adminLoginAttempts($ip);
        Redis::incr($key);
        Redis::expire($key, RedisKeys::TTL_LOGIN_ATTEMPTS);
    }

    // 验证码校验：取出即删，大小写不敏感
    public static function checkImgCaptcha(?string $uuid, ?string $code): void
    {
        $stored = $uuid ? Redis::get(RedisKeys::captchaImg($uuid)) : null;
        if ($stored === null || $stored === '' || strtolower((string) $code) !== strtolower($stored)) {
            throw BizErrors::bizError('CAPTCHA_ERROR');
        }
        Redis::del(RedisKeys::captchaImg($uuid));
    }
}
