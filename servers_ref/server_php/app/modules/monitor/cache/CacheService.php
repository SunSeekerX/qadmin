<?php

namespace app\modules\monitor\cache;

use support\Redis;
use app\common\ApiException;
use app\common\Logger;
use app\modules\system\i18n\BizErrors;

// 缓存监控服务（对齐 NestJS mon_cache.service.ts + mon_cache.constant.ts）
// 纯静态方法，仅用 predis（support\Redis）。一律 SCAN，禁止 KEYS
//
// 缓存分类逐字对齐 NestJS cacheList（15 细类，qadmin:captcha / qadmin:admin:* / qadmin:sys:*，
// 见 app\common\RedisKeys）。getKeys/clearName 按 `${cacheName}:*` SCAN。
// 故意排除运行态协同 key（qadmin:workers/worker:*、分布式锁、防重复提交），它们是运行态权威数据不是"缓存"，
// 清理会破坏多后端协同。安全边界拒绝任何不落在 15 细类前缀下的 key。
class CacheService
{
    // 缓存分类（cacheName 为 key 前缀，remark 中文说明），逐字对齐 NestJS cacheList
    private const CACHE_LIST = [
        ['cacheName' => 'qadmin:captcha', 'remark' => '验证码'],
        ['cacheName' => 'qadmin:admin:token', 'remark' => '用户Token'],
        ['cacheName' => 'qadmin:admin:tokens', 'remark' => '用户多会话Token'],
        ['cacheName' => 'qadmin:admin:version', 'remark' => 'Token版本号'],
        ['cacheName' => 'qadmin:admin:name', 'remark' => '用户名缓存'],
        ['cacheName' => 'qadmin:admin:nick_name', 'remark' => '昵称缓存'],
        ['cacheName' => 'qadmin:admin:dept_id', 'remark' => '部门ID缓存'],
        ['cacheName' => 'qadmin:admin:dept_name', 'remark' => '部门名缓存'],
        ['cacheName' => 'qadmin:admin:permissions', 'remark' => '用户权限'],
        ['cacheName' => 'qadmin:admin:role_keys', 'remark' => '角色标识'],
        ['cacheName' => 'qadmin:admin:roles', 'remark' => '用户角色'],
        ['cacheName' => 'qadmin:admin:online', 'remark' => '在线用户'],
        ['cacheName' => 'qadmin:admin:login_attempts', 'remark' => '登录失败计数'],
        ['cacheName' => 'qadmin:sys:config', 'remark' => '系统配置缓存'],
        ['cacheName' => 'qadmin:sys:dict', 'remark' => '系统字典缓存'],
    ];

    // 安全边界：cacheName 必须是白名单细类，否则拒绝（对齐 NestJS assertCacheName）
    private static function assertCacheName(string $cacheName): void
    {
        foreach (self::CACHE_LIST as $item) {
            if ($item['cacheName'] === $cacheName) {
                return;
            }
        }
        throw BizErrors::bizError('FORBIDDEN');
    }

    // 安全边界：cacheKey 必须落在某细类前缀下（`${cacheName}:` 开头），否则拒绝
    // 防绕过 UI 直接读/删 qadmin:workers、分布式锁等运行态 key（破坏多后端协同）。对齐 NestJS assertCacheKey
    private static function assertCacheKey(string $cacheKey): void
    {
        foreach (self::CACHE_LIST as $item) {
            if (str_starts_with($cacheKey, $item['cacheName'] . ':')) {
                return;
            }
        }
        throw BizErrors::bizError('FORBIDDEN');
    }

    // 安全边界：getValue 的 cacheKey 必须属于其声明的 cacheName（对齐 NestJS assertCacheKeyBelongsToName）
    private static function assertCacheKeyBelongsToName(string $cacheName, string $cacheKey): void
    {
        if (!str_starts_with($cacheKey, $cacheName . ':')) {
            throw BizErrors::bizError('FORBIDDEN');
        }
    }

    // ========== overview ==========

    // GET /monitor/cache：DBSIZE + 完整 INFO 解析 + 命中统计（对齐 NestJS getRedisInfo）
    public static function overview(): array
    {
        $info = self::redisInfoFlat();
        return [
            'dbSize' => (int) Redis::dbsize(),
            'commandStats' => [
                ['name' => '缓存命中成功', 'value' => $info['keyspace_hits'] ?? '0'],
                ['name' => '缓存命中失败', 'value' => $info['keyspace_misses'] ?? '0'],
            ],
            'info' => $info,
        ];
    }

    // predis info() 返回分段嵌套数组，摊平成 NestJS parseInfo 的 key:value 扁平表
    private static function redisInfoFlat(): array
    {
        $raw = Redis::info();
        if (!is_array($raw)) {
            return [];
        }
        $flat = [];
        foreach ($raw as $key => $value) {
            // 分段（Server/Clients/...）下钻一层；顶层标量直接收
            if (is_array($value)) {
                foreach ($value as $subKey => $subValue) {
                    if (!is_array($subValue)) {
                        $flat[$subKey] = $subValue;
                    }
                }
            } else {
                $flat[$key] = $value;
            }
        }
        return $flat;
    }

    // ========== names ==========

    // GET /monitor/cache/getNames：15 细类列表（cacheName + 中文 remark）
    public static function names(): array
    {
        return self::CACHE_LIST;
    }

    // ========== keys ==========

    // GET /monitor/cache/getKeys/{cacheName}：按 `${cacheName}:*` SCAN 去重，返回字符串数组（顺序未定）
    public static function keys(string $cacheName): array
    {
        self::assertCacheName($cacheName);
        $set = [];
        $cursor = '0';
        do {
            [$cursor, $batch] = Redis::scan($cursor, ['MATCH' => "$cacheName:*", 'COUNT' => 200]);
            foreach ($batch ?: [] as $key) {
                $set[$key] = true;
            }
        } while ((string) $cursor !== '0');
        return array_keys($set);
    }

    // ========== value ==========

    // GET /monitor/cache/getValue/{cacheName}/{cacheKey}：按类型读值，非 string 转 2 空格缩进 JSON
    public static function value(string $cacheName, string $cacheKey): array
    {
        if ($cacheName === '' || $cacheKey === '') {
            throw new ApiException('参数错误');
        }
        // 白名单：cacheName 必须是细类，cacheKey 必须落在细类前缀下且属于声明的 cacheName，防读任意 key（含会话 token、运行态）
        self::assertCacheName($cacheName);
        self::assertCacheKey($cacheKey);
        self::assertCacheKeyBelongsToName($cacheName, $cacheKey);
        try {
            $type = (string) Redis::type($cacheKey);
        } catch (\Throwable $e) {
            Logger::error('cache', "TYPE 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            throw new ApiException('读取缓存失败');
        }
        // predis 的 type 返回 Status 对象，转字符串后为 string/hash/list/set/zset/none
        if ($type === 'none') {
            throw new ApiException('缓存不存在');
        }

        try {
            $cacheValue = match ($type) {
                'string' => (string) Redis::get($cacheKey),
                'hash' => self::jsonIndent(Redis::hgetall($cacheKey) ?: []),
                'list' => self::jsonIndent(Redis::lrange($cacheKey, 0, 99) ?: []),
                'set' => self::jsonIndent(Redis::smembers($cacheKey) ?: []),
                'zset' => self::jsonIndent(self::zsetPairs($cacheKey)),
                default => $type,
            };
        } catch (\Throwable $e) {
            Logger::error('cache', "读取值失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            throw new ApiException('读取缓存失败');
        }

        return ['cacheName' => $cacheName, 'cacheKey' => $cacheKey, 'cacheValue' => $cacheValue];
    }

    // zset WITHSCORES -> [{Member, Score}]
    private static function zsetPairs(string $cacheKey): array
    {
        $raw = Redis::zrange($cacheKey, 0, 99, ['WITHSCORES' => true]) ?: [];
        $pairs = [];
        foreach ($raw as $member => $score) {
            $pairs[] = ['Member' => (string) $member, 'Score' => (float) $score];
        }
        return $pairs;
    }

    // json.MarshalIndent 等价：2 空格缩进，不转义中文/斜杠
    private static function jsonIndent($value): string
    {
        return json_encode($value, JSON_PRETTY_PRINT | JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
    }

    // ========== clear ==========

    // DELETE /monitor/cache/clearCacheName/{cacheName}：按 `${cacheName}:*` SCAN+DEL
    public static function clearName(string $cacheName): void
    {
        self::assertCacheName($cacheName);
        self::scanDel("$cacheName:*", 200);
    }

    // DELETE /monitor/cache/clearCacheKey/{cacheKey}：strip 前导 / 后单 key DEL；空 key 也返回 ok
    public static function clearKey(string $cacheKey): void
    {
        $cacheKey = ltrim($cacheKey, '/');
        if ($cacheKey === '') {
            return;
        }
        // 单 key 白名单：防删任意 key（强制登出/破坏 cron 锁与运行态）。对齐 NestJS assertCacheKey
        self::assertCacheKey($cacheKey);
        try {
            Redis::del($cacheKey);
        } catch (\Throwable $e) {
            Logger::error('cache', "清理单 key 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            throw new ApiException('清理缓存失败');
        }
    }

    // DELETE /monitor/cache/clearCacheAll：清空 15 细类列出的应用缓存（登录态/配置/字典/验证码）
    // 刻意不清运行态协同 key（workers/锁/防重复提交）：清掉会误删其他后端 worker、破坏多端调度互斥
    public static function clearAll(): void
    {
        foreach (self::CACHE_LIST as $item) {
            self::clearName($item['cacheName']);
        }
    }

    // SCAN 游标循环删除，任何 redis 错误 -> 清理缓存失败
    private static function scanDel(string $pattern, int $count): void
    {
        try {
            $cursor = '0';
            do {
                [$cursor, $keys] = Redis::scan($cursor, ['MATCH' => $pattern, 'COUNT' => $count]);
                if ($keys) {
                    Redis::del(...$keys);
                }
            } while ((string) $cursor !== '0');
        } catch (\Throwable $e) {
            Logger::error('cache', "SCAN/DEL 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            throw new ApiException('清理缓存失败');
        }
    }
}
