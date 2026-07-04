<?php

namespace app\common;

use support\Redis;
use Workerman\Timer;

// 分布式锁，与 NestJS DistributedLockService / Go rds 同协议（SET PX NX + Lua compare-and-del）
// 长任务需要 TTL/3 周期续租，避免运行锁/清理锁在执行中途过期被其它 worker 重入
class DistributedLock
{
    // 16 字节随机 owner token
    private static function genToken(): string
    {
        return bin2hex(random_bytes(16));
    }

    // 获取锁，返回 token 或 null
    public static function tryAcquire(string $lockKey, int $ttlMs): ?string
    {
        $token = self::genToken();
        $ok = Redis::set($lockKey, $token, 'PX', $ttlMs, 'NX');
        return $ok ? $token : null;
    }

    public static function release(string $lockKey, string $token): bool
    {
        return (int) Redis::eval(Lua::LOCK_RELEASE, 1, $lockKey, $token) === 1;
    }

    public static function renew(string $lockKey, string $token, int $ttlMs): bool
    {
        return (int) Redis::eval(Lua::LOCK_RENEW, 1, $lockKey, $token, (string) $ttlMs) === 1;
    }

    // 抢锁 -> 续租 -> 执行 -> 释放；抢不到返回 null（其他 worker 正在执行）
    public static function withLock(string $lockKey, callable $fn, int $ttlMs = 30000)
    {
        $token = self::tryAcquire($lockKey, $ttlMs);
        if ($token === null) {
            return null;
        }
        $timerId = null;
        $renewSec = max($ttlMs / 3000, 1);
        $timerId = Timer::add($renewSec, function () use ($lockKey, $token, $ttlMs, &$timerId) {
            try {
                if (!self::renew($lockKey, $token, $ttlMs) && $timerId !== null) {
                    Timer::del($timerId);
                    $timerId = null;
                }
            } catch (\Throwable $e) {
                Logger::error('lock', "续租失败: {$e->getMessage()}\n" . $e->getTraceAsString());
                if ($timerId !== null) {
                    Timer::del($timerId);
                    $timerId = null;
                }
            }
        });
        try {
            return $fn();
        } finally {
            if ($timerId !== null) {
                Timer::del($timerId);
            }
            self::release($lockKey, $token);
        }
    }
}
