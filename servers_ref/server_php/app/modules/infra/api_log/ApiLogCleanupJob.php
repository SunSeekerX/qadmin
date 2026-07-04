<?php

namespace app\modules\infra\api_log;

use Webman\Bootstrap;
use Workerman\Worker;
use Workerman\Timer;
use app\common\Env;
use app\common\RedisKeys;
use app\common\DistributedLock;
use app\common\Logger;

// API 日志定时清理（对齐 NestJS ApiLogCleanupJob 的 @Cron('0 0 2 * * *', timeZone=BIZ_TIMEZONE)）
// 每天业务时区 02:00 按保留天数删除过期访问/错误日志；
// 多实例 / 多后端（NestJS）共存下用分布式锁 lock:job:apiLogCleanup 保证全集群每天只清一次
//
// 作为 Webman Bootstrap：每个 worker 进程启动时尝试装一个每日定时器。为避免多 worker 重复装表，
// 仅在 0 号 worker（或 process 模式无 id 时）安装；真正的跨进程/跨端去重靠分布式锁。
class ApiLogCleanupJob implements Bootstrap
{
    // worker 启动钩子：仅 0 号 worker 安装每日定时器（其余 worker 跳过，靠锁兜底也无副作用）
    public static function start(?Worker $worker): void
    {
        if (filter_var(getenv('DISABLE_CRON') ?: 'false', FILTER_VALIDATE_BOOLEAN)) {
            return;
        }
        if ($worker !== null && $worker->id !== 0) {
            return;
        }
        // 每 60s 检查一次是否到业务时区 02:00 这一分钟；到点则尝试清理（抢锁保证全局一次）
        // 进程恒 UTC，业务日界判定须显式转业务时区（对齐 NestJS @Cron timeZone=BIZ_TIMEZONE）
        Timer::add(60, function () {
            $nowBiz = (new \DateTime('now', new \DateTimeZone('UTC')))->setTimezone(new \DateTimeZone(Env::bizTimezone()));
            if ($nowBiz->format('H:i') !== '02:00') {
                return;
            }
            self::handle();
        });
    }

    // 执行清理：抢分布式锁 -> 按保留天数分批删除。抢不到锁说明别的后端在清，静默跳过
    public static function handle(): void
    {
        try {
            DistributedLock::withLock(
                RedisKeys::cronTrackerLock('infra.apiLogCleanup'),
                function () {
                    $accessDays = (int) (getenv('API_ACCESS_LOG_RETENTION_DAYS') !== false ? getenv('API_ACCESS_LOG_RETENTION_DAYS') : 7);
                    $errorDays = (int) (getenv('API_ERROR_LOG_RETENTION_DAYS') !== false ? getenv('API_ERROR_LOG_RETENTION_DAYS') : 30);
                    Logger::info('apiLogCleanup', "start accessDays=$accessDays errorDays=$errorDays");
                    // 保留天数为 0 时关闭对应清理
                    if ($accessDays > 0) {
                        $deleted = ApiLogService::cleanAccessBefore(self::daysAgo($accessDays));
                        Logger::info('apiLogCleanup', "access deleted=$deleted");
                    }
                    if ($errorDays > 0) {
                        $deleted = ApiLogService::cleanErrorBefore(self::daysAgo($errorDays));
                        Logger::info('apiLogCleanup', "error deleted=$deleted");
                    }
                },
                RedisKeys::TTL_API_LOG_CLEANUP_MS,
            );
        } catch (\Throwable $e) {
            Logger::error('apiLogCleanup', "清理失败\n" . (string) $e);
        }
    }

    // 当前时间往前 n 天，返回 UTC datetime 字符串（与 create_time 存储一致）
    private static function daysAgo(int $days): string
    {
        return gmdate('Y-m-d H:i:s', time() - $days * 86400);
    }
}
