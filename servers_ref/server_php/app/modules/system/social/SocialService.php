<?php

namespace app\modules\system\social;

use support\Db;
use support\Redis;
use app\common\RedisKeys;
use app\common\ApiException;
use app\common\Jwt;
use app\common\Env;
use app\common\Logger;
use app\modules\system\user\UserService;
use app\modules\login\AuthService;
use app\modules\login\LoginService;
use app\modules\system\tenant\TenantService;
use app\modules\system\tenant\TenantContext;
use app\modules\system\i18n\BizErrors;

// 社交登录服务：静态方法 + query builder，关联在代码里拼，无 ORM 关系。逐行对齐 NestJS SocialService
// 三表无前缀（social_client / social_user / social_user_bind），无 tenant_id，社交数据全局共享
// 令牌发放走 issueTokenForSocial：对齐 NestJS——忽略租户全局查 user → validTenant → 按用户真实租户签发
class SocialService
{
    // 版本号原子写：SET NX + GET，首次写 1，后续读不覆盖（与 LoginService 完全一致，跨端通用）
    private const VERSION_LUA = "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])";

    // 取启用的客户端配置（status=0），不存在/停用抛错
    // client_secret 按 NestJS 忠实存取明文：三套后端共库读写，加密会让 NestJS/Go/Rust 把密文当 secret 发给 OAuth 平台（见 gotcha）
    private static function getClient(string $type): object
    {
        $client = Db::table('social_client')->where('type', $type)->where('status', '0')->first();
        if (!$client) {
            throw new ApiException("社交平台[$type]未配置或已停用");
        }
        return $client;
    }

    // 构建授权跳转地址：固定键序 client_id/redirect_uri/response_type/scope/state，RFC1738（空格转 +）
    // scope/state 为空仍发出（scope=&state=），与 NestJS URLSearchParams 输出一致
    public static function buildAuthorizeUrl(string $type, string $redirectUri, string $state = ''): string
    {
        $client = self::getClient($type);
        $params = http_build_query([
            'client_id' => $client->client_id,
            'redirect_uri' => $redirectUri,
            'response_type' => 'code',
            'scope' => $client->scope ?: '',
            'state' => $state ?: '',
        ]);
        return $client->authorize_url . '?' . $params;
    }

    // 授权码换 token 再取用户信息，upsert 社交用户（标准 OAuth2）。外部 HTTP 用 curl，不因 4xx/5xx 抛错
    public static function exchangeUser(string $type, string $code, string $redirectUri): object
    {
        $client = self::getClient($type);

        // 1) code 换 token：POST x-www-form-urlencoded
        $tokenBody = http_build_query([
            'client_id' => $client->client_id,
            'client_secret' => $client->client_secret,
            'code' => $code,
            'grant_type' => 'authorization_code',
            'redirect_uri' => $redirectUri,
        ]);
        $tokenRaw = self::httpRequest('POST', $client->token_url, [
            'Content-Type: application/x-www-form-urlencoded',
            'Accept: application/json',
        ], $tokenBody);
        $tokenJson = json_decode($tokenRaw, true);
        $tokenJson = is_array($tokenJson) ? $tokenJson : [];
        $accessToken = $tokenJson['access_token'] ?? null;
        if (!$accessToken) {
            throw new ApiException('获取访问令牌失败');
        }

        // 2) 取用户信息：GET Bearer
        $userRaw = self::httpRequest('GET', $client->user_info_url, [
            'Authorization: Bearer ' . $accessToken,
            'Accept: application/json',
        ], null);
        $userInfo = json_decode($userRaw, true);
        $userInfo = is_array($userInfo) ? $userInfo : [];

        // String(x ?? '')：数字/布尔强转字符串（GitHub 数字 id 12345 -> "12345"），保证跨端 (client_type,openid) 一致
        $openid = self::coerceString($userInfo[$client->openid_field] ?? null);
        if ($openid === '') {
            throw new ApiException('获取社交用户标识失败');
        }
        $nickname = self::coerceString($userInfo[$client->nickname_field] ?? null);
        $avatar = self::coerceString($userInfo[$client->avatar_field] ?? null);

        // 3) upsert social_user by (client_type, openid)。无唯一索引，读改写非原子（忠实保留竞态，见 gotcha）
        $now = gmdate('Y-m-d H:i:s');
        $rawInfo = json_encode($userInfo, JSON_UNESCAPED_UNICODE);
        $social = Db::table('social_user')->where('client_type', $type)->where('openid', $openid)->first();
        if ($social) {
            Db::table('social_user')->where('id', $social->id)->update([
                'nickname' => $nickname, 'avatar' => $avatar, 'raw_info' => $rawInfo, 'update_time' => $now,
            ]);
            $social->nickname = $nickname;
            $social->avatar = $avatar;
            return $social;
        }
        $id = Db::table('social_user')->insertGetId([
            'client_type' => $type, 'openid' => $openid, 'nickname' => $nickname, 'avatar' => $avatar,
            'raw_info' => $rawInfo, 'create_time' => $now, 'update_time' => $now,
        ]);
        return (object) ['id' => $id, 'client_type' => $type, 'openid' => $openid, 'nickname' => $nickname, 'avatar' => $avatar];
    }

    // 社交登录：换社交用户并解析其绑定的后台用户编号，未绑定返回 null
    public static function resolveLoginUser(string $type, string $code, string $redirectUri): ?int
    {
        $social = self::exchangeUser($type, $code, $redirectUri);
        $bind = Db::table('social_user_bind')->where('client_type', $type)->where('social_user_id', $social->id)->first();
        return $bind ? (int) $bind->user_id : null;
    }

    // 绑定第三方账号到当前用户：已绑他人抛错；已绑自己幂等返回；否则插入
    public static function bind(int $userId, string $type, string $code, string $redirectUri): void
    {
        $social = self::exchangeUser($type, $code, $redirectUri);
        $exist = Db::table('social_user_bind')->where('client_type', $type)->where('social_user_id', $social->id)->first();
        if ($exist && (int) $exist->user_id !== $userId) {
            throw new ApiException('该社交账号已绑定其他用户');
        }
        if ($exist) {
            return;
        }
        $now = gmdate('Y-m-d H:i:s');
        Db::table('social_user_bind')->insert([
            'user_id' => $userId, 'client_type' => $type, 'social_user_id' => $social->id,
            'create_time' => $now, 'update_time' => $now,
        ]);
    }

    // 解绑：删除当前用户该平台绑定，0 行不报错
    public static function unbind(int $userId, string $type): void
    {
        Db::table('social_user_bind')->where('user_id', $userId)->where('client_type', $type)->delete();
    }

    // 我的绑定列表：当前用户全部绑定，无排序（对齐 NestJS find({where:{userId}})）
    public static function myBinds(int $userId): array
    {
        $rows = Db::table('social_user_bind')->where('user_id', $userId)->get()->all();
        return array_map([self::class, 'mapBindRow'], $rows);
    }

    // ========== 客户端配置 ==========

    // 新增：只写 dto 中出现的列，缺省列靠 MySQL 列默认；create_time/update_time = UTC now
    public static function addClient(array $dto): void
    {
        $now = gmdate('Y-m-d H:i:s');
        Db::table('social_client')->insert($dto + ['create_time' => $now, 'update_time' => $now]);
    }

    // 编辑：先校验存在性，再更新出现的列 + update_time
    public static function updateClient(array $dto): void
    {
        $id = $dto['id'];
        unset($dto['id']);
        $exist = Db::table('social_client')->where('id', $id)->first();
        if (!$exist) {
            throw new ApiException('客户端配置不存在');
        }
        // client_secret 留空/打码值则保持原值，避免把出参打码的 ****** 写回（对齐 NestJS isMaskedOrEmpty）
        if (array_key_exists('client_secret', $dto) && self::isMaskedOrEmpty($dto['client_secret'])) {
            $dto['client_secret'] = $exist->client_secret;
        }
        Db::table('social_client')->where('id', $id)->update(
            $dto + ['update_time' => gmdate('Y-m-d H:i:s')]
        );
    }

    // 删除：单条 SQL whereIn，缺失 id 不报错
    public static function deleteClient(array $ids): void
    {
        $idArr = array_values(array_filter(array_map('intval', $ids), fn ($v) => $v > 0));
        if (!$idArr) {
            return;
        }
        Db::table('social_client')->whereIn('id', $idArr)->delete();
    }

    // 分页查询：findAndCount 双查（rows + count），order create_time asc，take=0 复刻 LIMIT 0
    public static function clientList(array $filter, int $skip, int $take): array
    {
        $build = function () use ($filter) {
            $q = Db::table('social_client');
            if (!empty($filter['name'])) {
                $q->where('name', 'like', '%' . $filter['name'] . '%');
            }
            if (!empty($filter['status'])) {
                $q->where('status', $filter['status']);
            }
            return $q;
        };
        $total = (int) $build()->count();
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderBy('create_time', 'asc')->offset($skip)->limit($take)->get()->all();
        return ['rows' => array_map([self::class, 'mapClientRow'], $rows), 'total' => $total];
    }

    // 详情：不存在返回 null（不抛错）
    public static function findClientById(int $id): ?array
    {
        $row = Db::table('social_client')->where('id', $id)->first();
        return $row ? self::mapClientRow($row) : null;
    }

    // ========== 令牌发放（复刻 LoginService::issueToken，跨端 session 写入必须字节一致）==========

    // 社交登录发放令牌：与 LoginService::issueToken 一致，按用户真实 tenant_id 签发（跨端 session 字节一致）
    public static function issueTokenForSocial(int $userId, string $ip, string $ua): string
    {
        AuthService::resetLoginAttempts($ip);
        $sid = substr(bin2hex(random_bytes(8)), 0, 12);
        // [人工决策-2026-06-29 14:45:33] 社交登录对齐 NestJS issueTokenForSocial：忽略租户过滤全局查 user → 复核 del/status → validTenant → 按真实租户签发
        $userInfo = TenantContext::runIgnore(fn() => UserService::findById($userId));
        if (!$userInfo || ($userInfo->del_flag ?? '2') !== '0') {
            throw BizErrors::bizError('USER_NOT_EXIST');
        }
        if (($userInfo->status ?? '1') !== '0') {
            throw BizErrors::bizError('USER_DISABLED');
        }
        $tenantId = (int) ($userInfo->tenant_id ?? 0);
        if (TenantContext::isEnabled()) {
            TenantService::validTenant($tenantId);
            TenantContext::setTenantId($tenantId);
        }
        $version = (int) Redis::eval(self::VERSION_LUA, 1, RedisKeys::adminVersion($userId), '1');
        $jwt = Jwt::generate($userId, $version, $sid, $tenantId);
        $ttl = RedisKeys::TTL_ADMIN_TOKEN;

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
        // 加载权限/角色/部门缓存（复用 LoginService 公共方法，与账号密码登录完全一致）
        LoginService::getInfo($userId);
        self::addLogininfor($ip, $ua, '登录成功', $userId, $userInfo->user_name ?? '', $userInfo->dept_id ?? null, $sid, $jwt, '0');
        return $jwt;
    }

    private static function clearUserOnlineSessions(int $userId): void
    {
        Redis::del(RedisKeys::adminOnline($userId));
        $cursor = '0';
        $pattern = RedisKeys::adminOnlinePattern($userId);
        do {
            [$cursor, $keys] = Redis::scan($cursor, ['MATCH' => $pattern, 'COUNT' => 50]);
            if ($keys) {
                Redis::del(...$keys);
            }
        } while ((string) $cursor !== '0');
    }

    // 写登录日志 + 在线会话（成功才写在线），逐行对齐 LoginService::addLogininfor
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

    // ========== 工具 ==========

    // 外部 OAuth HTTP（curl）。不因 4xx/5xx 抛错（对齐 NestJS loggedFetch 无 res.ok 检查），返回响应体字符串
    // 标签 OAuth2：dev 期打印请求行便于联调
    private static function httpRequest(string $method, string $url, array $headers, ?string $body): string
    {
        if (Env::isDev()) {
            Logger::debug('OAuth2', "$method $url");
        }
        $ch = curl_init($url);
        curl_setopt($ch, CURLOPT_CUSTOMREQUEST, $method);
        curl_setopt($ch, CURLOPT_HTTPHEADER, $headers);
        curl_setopt($ch, CURLOPT_RETURNTRANSFER, true);
        curl_setopt($ch, CURLOPT_TIMEOUT, 15);
        if ($body !== null) {
            curl_setopt($ch, CURLOPT_POSTFIELDS, $body);
        }
        $resp = curl_exec($ch);
        curl_close($ch);
        // 网络层失败返回空串，落到 access_token / openid 缺失校验产生中文错误
        return is_string($resp) ? $resp : '';
    }

    // String(x ?? '') 语义：null/缺失 -> ''；数字 -> 十进制字符串；布尔 -> 'true'/'false'；其余强转字符串
    private static function coerceString($val): string
    {
        if ($val === null) {
            return '';
        }
        if (is_bool($val)) {
            return $val ? 'true' : 'false';
        }
        if (is_array($val)) {
            return json_encode($val, JSON_UNESCAPED_UNICODE);
        }
        return (string) $val;
    }

    // 绑定行：snake_case -> camelCase，时间转 ISO-8601 UTC（.000Z），不含 version（select:false）
    private static function mapBindRow(object $row): array
    {
        return [
            'id' => $row->id,
            'userId' => $row->user_id,
            'clientType' => $row->client_type,
            'socialUserId' => $row->social_user_id,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
        ];
    }

    // 客户端行：全列 camelCase（不含 version）；clientSecret 出参打码 ******（对齐 NestJS @Sensitive），编辑回传打码值时 updateClient 保持原值
    private static function mapClientRow(object $row): array
    {
        return [
            'id' => $row->id,
            'name' => $row->name,
            'type' => $row->type,
            'clientId' => $row->client_id,
            'clientSecret' => self::maskSecret($row->client_secret),
            'authorizeUrl' => $row->authorize_url,
            'tokenUrl' => $row->token_url,
            'userInfoUrl' => $row->user_info_url,
            'scope' => $row->scope,
            'openidField' => $row->openid_field,
            'nicknameField' => $row->nickname_field,
            'avatarField' => $row->avatar_field,
            'status' => $row->status,
            'createTime' => self::toIso($row->create_time),
            'updateTime' => self::toIso($row->update_time),
            'createBy' => $row->create_by,
            'updateBy' => $row->update_by,
            'remark' => $row->remark,
        ];
    }

    // 凭据出参打码：非空值整体替换为 ******（对齐 NestJS @Sensitive(password)）
    private static function maskSecret(?string $value): ?string
    {
        return ($value === null || $value === '') ? $value : '******';
    }

    // 打码值(纯 * 串)或留空视为「不修改」（对齐 NestJS isMaskedOrEmpty）
    private static function isMaskedOrEmpty(?string $value): bool
    {
        return $value === null || $value === '' || preg_match('/^\*+$/', $value) === 1;
    }

    // DB datetime -> ISO-8601 毫秒 + Z（与 PostService/ConfigService.toIso 一致，各模块输出统一）
    private static function toIso(?string $dt): ?string
    {
        if (!$dt) {
            return null;
        }
        $t = strtotime($dt . ' UTC');
        $ms = 0;
        if (str_contains($dt, '.')) {
            $frac = substr(strrchr($dt, '.'), 1);
            $ms = (int) substr(str_pad($frac, 3, '0'), 0, 3);
        }
        return gmdate('Y-m-d\TH:i:s', $t) . sprintf('.%03dZ', $ms);
    }
}
