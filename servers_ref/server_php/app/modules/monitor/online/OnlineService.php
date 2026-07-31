<?php

namespace app\modules\monitor\online;

use support\Redis;
use app\common\RedisKeys;

// 在线用户服务：逐行对齐 NestJS online.service.ts。纯 Redis 运行态读写，不碰 DB
// 用 SCAN 不用 KEYS（CLAUDE.md 规则）。key 逐字对齐 NestJS（qadmin:admin:online:*）
class OnlineService
{
    // 查询在线用户：SCAN qadmin:admin:online:* -> 批量 GET -> 解析 JSON -> 子串过滤
    public static function online(string $ipaddr = '', string $userName = ''): array
    {
        $allOnline = [];
        $cursor = '0';
        do {
            [$cursor, $keys] = Redis::scan($cursor, ['MATCH' => 'qadmin:admin:online:*', 'COUNT' => 100]);
            foreach ($keys ?: [] as $key) {
                // 逐 key GET（对齐 NestJS pipeline.get 的批量取值，沿用本端 CacheService 约定，不用 pipeline/KEYS）
                $val = Redis::get($key);
                if (!$val) {
                    continue;
                }
                $data = json_decode($val, true);
                // JSON 解析失败或缺 userName 静默跳过（对齐 NestJS try/catch + push 守卫）
                if (is_array($data) && !empty($data['userName'])) {
                    // jwtToken 是别人会话的活 bearer token（登录时随 online JSON 落 Redis 供精确强退用），原样回吐
                    // 等于任何持 monitor:online:query 的账号都能拿走他人登录态形成会话劫持，读取侧必须剔除
                    unset($data['jwtToken']);
                    // 会话剩余有效期：沿用本端逐 key 取值风格再补一条 TTL（写入侧 TTL 与 JWT exp 同源）
                    // TTL 负值两种：-1 无过期时间；-2 恰在 GET 与 TTL 之间过期，GET 既已拿到值，按 0 表达“即将失效”
                    $ttl = (int) Redis::ttl($key);
                    $data['expireSec'] = $ttl === -2 ? 0 : $ttl;
                    // 格式对齐同记录的 loginTime（UTC 裸串，前端按 UTC 解析后转业务时区）
                    $data['expireTime'] = $data['expireSec'] >= 0
                        ? gmdate('Y-m-d\TH:i:s', time() + $data['expireSec'])
                        : '';
                    $allOnline[] = $data;
                }
            }
        } while ((string) $cursor !== '0');

        // 子串过滤（大小写敏感，内存中完成）。缺 ipaddr 的记录被 && 短路丢弃，对齐 NestJS item.ipaddr?.includes
        $rows = array_values(array_filter($allOnline, function ($item) use ($ipaddr, $userName) {
            return isset($item['ipaddr']) && str_contains($item['ipaddr'], $ipaddr)
                && isset($item['userName']) && str_contains($item['userName'], $userName);
        }));
        return ['rows' => $rows, 'total' => count($rows)];
    }

    // 单条强退：只踢指定 session，不影响同用户的其他会话（对齐 NestJS deletOnline）
    public static function deletOnline(string $tokenKey): void
    {
        $raw = Redis::get($tokenKey);
        // key 不存在直接返回（幂等，仍返回 200 Ok）
        if (!$raw) {
            return;
        }
        $data = json_decode($raw, true);
        if (is_array($data) && !empty($data['jwtToken'])) {
            // userId = 去掉字面前缀后第一段（对齐 NestJS split(':')[0]）
            $parts = explode(':', substr($tokenKey, strlen('qadmin:admin:online:')));
            $userId = $parts[0];
            // 仅当单会话 token key 等于该会话 JWT 时删除
            $singleToken = Redis::get(RedisKeys::adminToken($userId));
            if ($singleToken === $data['jwtToken']) {
                Redis::del(RedisKeys::adminToken($userId));
            }
            // 从多会话 Set 移除该条 token
            Redis::srem(RedisKeys::adminTokens($userId), $data['jwtToken']);
        }
        // 无条件删除这条 online key（解析失败/无 jwtToken 也删）
        Redis::del($tokenKey);
    }
}
