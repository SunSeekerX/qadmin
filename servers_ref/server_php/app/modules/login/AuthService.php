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
    // 校验 token（单/多会话 + 密码版本 + DB 用户状态 + 租户回绑），返回真实租户号
    public static function validateToken(int $userId, int $pv, string $token, int $tokenTenant): int
    {
        $single = Redis::get(RedisKeys::adminToken($userId));
        if ($single !== $token) {
            if (!Redis::sismember(RedisKeys::adminTokens($userId), $token)) {
                throw BizErrors::bizError('SESSION_EXPIRED');
            }
        }
        $storedPv = Redis::get(RedisKeys::adminVersion($userId));
        if ($storedPv === null || (int) $storedPv !== $pv) {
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
        if (Env::tenantEnable() && $rowTenant !== $tokenTenant) {
            throw BizErrors::bizError('TENANT_CHANGED');
        }
        return $rowTenant;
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
