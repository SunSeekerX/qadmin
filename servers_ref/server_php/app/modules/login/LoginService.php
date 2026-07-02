<?php

namespace app\modules\login;

use support\Db;
use support\Redis;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\Jwt;
use app\common\Crypto;
use app\common\Env;
use app\modules\system\i18n\BizErrors;
use app\modules\system\user\UserService;
use app\modules\system\menu\MenuService;
use app\modules\system\tenant\TenantService;
use app\modules\system\tenant\TenantContext;

// 登录服务：发令牌 / getInfo / 构路由 / 登出 / 登录日志。逐行对齐 server_py login_service.py
class LoginService
{
    // 版本号原子写：SET NX + GET，首次写 1，后续读不覆盖
    private const VERSION_LUA = "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])";

    // 创建图片验证码（对齐 NestJS createImageCaptcha(force)）：
    // 登录场景仅在同 IP 失败达阈值后才下发，force=true（如租户自助注册）强制下发防滥用；不需要时不生成图
    public static function createImageCaptcha(string $ip, bool $force = false): array
    {
        $captchaEnabled = $force || AuthService::loginAttempts($ip) >= 3;
        if (!$captchaEnabled) {
            return ['captchaEnabled' => false];
        }
        [$svg, $answer] = Captcha::math();
        $uuid = bin2hex(random_bytes(16));
        Redis::setex(RedisKeys::captchaImg($uuid), RedisKeys::TTL_CAPTCHA, $answer);
        return ['captchaEnabled' => true, 'img' => $svg, 'uuid' => $uuid];
    }

    // 账号密码登录：验证码闸门 + 校验 + 失败计数，成功发令牌
    public static function login(string $username, string $password, ?string $uuid, ?string $code, string $ip, string $ua, ?int $clientTenantId = null): string
    {
        // [人工决策-2026-06-29 14:45:33] 多租户全端移植：登录先校验客户端租户合法并设上下文，使 validateUser 在该租户内查 user（对齐 NestJS LocalStrategy）
        if (TenantContext::isEnabled()) {
            if ($clientTenantId === null) {
                throw BizErrors::bizError('TENANT_MISSING');
            }
            TenantService::validTenant($clientTenantId);
            TenantContext::setTenantId($clientTenantId);
        }
        if (AuthService::loginAttempts($ip) >= 3) {
            AuthService::checkImgCaptcha($uuid, $code);
        }
        try {
            $user = self::validateUser($username, $password);
        } catch (ApiException $e) {
            AuthService::incrementLoginAttempts($ip);
            self::addLogininfor($ip, $ua, $e->getMessage(), 0, $username, null, null, null, '1');
            throw $e;
        }
        AuthService::resetLoginAttempts($ip);
        return self::issueToken($user, $ip, $ua);
    }

    private static function validateUser(string $username, string $password): object
    {
        $user = UserService::findOneByUsername($username);
        if (!$user) {
            throw BizErrors::bizError('USER_PASSWORD_ERROR');
        }
        $ok = Crypto::checkBcrypt($password, $user->password);
        if (!$ok) {
            throw BizErrors::bizError('USER_PASSWORD_ERROR');
        }
        return $user;
    }

    private static function issueToken(object $user, string $ip, string $ua): string
    {
        $userId = (int) $user->user_id;
        $sid = substr(bin2hex(random_bytes(8)), 0, 12);
        // [人工决策-2026-06-29 14:45:33] 多租户全端移植：登录按用户真实 tenant_id 签发（原写死 0），与 NestJS 一致；否则非系统租户用户跨端 token 互验被拒
        $tenantId = (int) ($user->tenant_id ?? 0);
        $version = (int) Redis::eval(self::VERSION_LUA, 1, RedisKeys::adminVersion($userId), '1');
        $jwt = Jwt::generate($userId, $version, $sid, $tenantId);
        $ttl = RedisKeys::TTL_ADMIN_TOKEN;

        $userInfo = UserService::findById($userId);
        $multi = !empty($userInfo->allow_multi_session) || Env::isDemo();
        if ($multi) {
            Redis::del(RedisKeys::adminOnline($userId));
            Redis::del(RedisKeys::adminToken($userId));
            Redis::sadd(RedisKeys::adminTokens($userId), $jwt);
            Redis::expire(RedisKeys::adminTokens($userId), $ttl);
        } else {
            self::clearUserOnlineSessions($userId);
            Redis::setex(RedisKeys::adminToken($userId), $ttl, $jwt);
        }
        self::getInfo($userId);
        self::addLogininfor($ip, $ua, '登录成功', $userId, $user->user_name, $user->dept_id ?? null, $sid, $jwt, '0');
        return $jwt;
    }

    // 取用户信息 + 写权限缓存
    public static function getInfo(int $userId): array
    {
        $user = UserService::findOneUserAllById($userId);
        if (!$user) {
            throw BizErrors::bizError('USER_INFO_CHANGED');
        }
        $deptId = $user['dept']['deptId'] ?? '';
        $deptName = $user['dept']['deptName'] ?? '';
        $roleKeys = array_map(fn ($r) => $r['roleKey'], $user['roles']);
        if (!$roleKeys) {
            $permissions = [];
        } elseif (in_array('admin', $roleKeys, true)) {
            $permissions = ['*:*:*'];
        } else {
            $permissions = MenuService::getAllPermissionsByRoles(array_map(fn ($r) => $r['roleId'], $user['roles']));
        }
        $ttl = RedisKeys::TTL_ADMIN_TOKEN;
        Redis::setex(RedisKeys::adminName($userId), $ttl, (string) $user['userName']);
        Redis::setex(RedisKeys::adminNickName($userId), $ttl, (string) $user['nickName']);
        Redis::setex(RedisKeys::adminDeptId($userId), $ttl, (string) $deptId);
        Redis::setex(RedisKeys::adminDeptName($userId), $ttl, (string) $deptName);
        Redis::setex(RedisKeys::adminPermissions($userId), $ttl, json_encode($permissions, JSON_UNESCAPED_UNICODE));
        Redis::setex(RedisKeys::adminRoleKeys($userId), $ttl, json_encode($roleKeys, JSON_UNESCAPED_UNICODE));
        Redis::setex(RedisKeys::adminRoles($userId), $ttl, json_encode($user['roles'], JSON_UNESCAPED_UNICODE));
        return ['permissions' => $permissions, 'roles' => $roleKeys, 'user' => $user];
    }

    public static function getRouterByUser(int $userId): array
    {
        $user = UserService::findOneUserAllById($userId);
        if (!$user) {
            return [];
        }
        $roleKeys = array_map(fn ($r) => $r['roleKey'], $user['roles']);
        $isAdmin = in_array('admin', $roleKeys, true);
        $roleIds = array_map(fn ($r) => $r['roleId'], $user['roles']);
        if (!$isAdmin && !$roleIds) {
            return [];
        }
        return MenuService::getMenuList($isAdmin, $roleIds);
    }

    // 退出登录：移除 token（单/多会话）+ 清当前会话在线 key
    public static function logout(string $token): void
    {
        $payload = Jwt::parseIgnoreExpiry($token);
        if (!$payload) {
            return;
        }
        $userId = (int) $payload['userId'];
        $sid = $payload['sid'] ?? null;
        $removed = Redis::srem(RedisKeys::adminTokens($userId), $token);
        if (!$removed) {
            if (Redis::get(RedisKeys::adminToken($userId)) === $token) {
                Redis::del(RedisKeys::adminToken($userId));
            }
        }
        if ($sid) {
            Redis::del(RedisKeys::adminOnlineSession($userId, $sid));
        }
        Redis::del(RedisKeys::adminOnline($userId));
    }

    private static function clearUserOnlineSessions(int $userId): void
    {
        Redis::del(RedisKeys::adminOnline($userId));
        self::scanDel(RedisKeys::adminOnlinePattern($userId));
    }

    private static function scanDel(string $pattern): void
    {
        $cursor = '0';
        do {
            [$cursor, $keys] = Redis::scan($cursor, ['MATCH' => $pattern, 'COUNT' => 50]);
            if ($keys) {
                Redis::del(...$keys);
            }
        } while ((string) $cursor !== '0');
    }

    // 写登录日志 + 在线会话（成功才写在线）
    private static function addLogininfor(string $ip, string $ua, string $msg, int $userId, ?string $userName, $deptId, ?string $sid, ?string $jwt, string $status): void
    {
        [$browser, $os] = self::parseUa($ua);
        $location = self::getLocation($ip);
        $loginTimeStr = gmdate('Y-m-d\TH:i:s');
        Db::table('mon_logininfor')->insert([
            'user_name' => $userName ?: '', 'ipaddr' => $ip, 'login_location' => $location,
            'browser' => $browser, 'os' => $os, 'status' => $status, 'msg' => $msg, 'login_time' => $loginTimeStr,
        ]);
        if ($status !== '0') {
            return;
        }
        $deptName = '';
        if ($deptId !== null) {
            $d = Db::table('sys_dept')->where('dept_id', $deptId)->first();
            if ($d) {
                $deptName = $d->dept_name;
            }
        }
        $onlineKey = $sid ? RedisKeys::adminOnlineSession($userId, $sid) : RedisKeys::adminOnline($userId);
        $online = [
            'userName' => $userName, 'ipaddr' => $ip, 'loginLocation' => $location, 'browser' => $browser, 'os' => $os,
            'status' => $status, 'msg' => $msg, 'loginTime' => $loginTimeStr, 'tokenId' => $onlineKey, 'deptName' => $deptName,
            'sessionId' => $sid, 'jwtToken' => $jwt,
        ];
        Redis::setex($onlineKey, RedisKeys::TTL_ADMIN_ONLINE, json_encode($online, JSON_UNESCAPED_UNICODE));
    }

    private static function parseUa(string $ua): array
    {
        $u = strtolower($ua);
        $browser = str_contains($u, 'edg') ? 'Edge'
            : (str_contains($u, 'chrome') ? 'Chrome'
            : (str_contains($u, 'firefox') ? 'Firefox'
            : (str_contains($u, 'safari') ? 'Safari' : 'Unknown')));
        $os = str_contains($u, 'windows') ? 'Windows'
            : ((str_contains($u, 'mac os') || str_contains($u, 'macintosh')) ? 'Mac OS'
            : (str_contains($u, 'android') ? 'Android'
            : ((str_contains($u, 'iphone') || str_contains($u, 'ios')) ? 'iOS'
            : (str_contains($u, 'linux') ? 'Linux' : 'Unknown'))));
        return [$browser, $os];
    }

    private static function getLocation(string $ip): string
    {
        if (in_array($ip, ['', '127.0.0.1', 'localhost', '::1'], true)
            || str_starts_with($ip, '10.') || str_starts_with($ip, '192.168.') || str_starts_with($ip, '172.')) {
            return '内网IP';
        }
        return '未知';
    }
}
