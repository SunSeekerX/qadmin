<?php

namespace app\modules\monitor\job;

use support\Db;
use app\common\DistributedLock;
use app\common\Logger;
use app\modules\system\tenant\TenantContext;
use app\modules\system\tenant\TenantService;
use Workerman\Timer;

// 定时任务 handler 注册表 + 执行逻辑（调度进程与「执行一次」共用）
// invoke_target = 命名 handler key；各模块在 boot() 登记同名 handler（跨端一致）
// 执行时尊重两个用户可配字段：concurrent(0允许/1禁止并发) 与 tenant_scope(0系统级/1按租户遍历)
class JobHandlers
{
    private const RUN_LOCK_TTL_MS = 3600000;
    private static array $handlers = [];
    private static bool $booted = false;

    public static function register(string $key, callable $fn): void
    {
        self::$handlers[$key] = $fn;
    }

    // 登记内置 handler（HTTP worker 与调度进程都会调到，保证两侧 has() 一致）
    public static function boot(): void
    {
        if (self::$booted) {
            return;
        }
        self::$booted = true;
        // 内置 demo handler：与 NestJS 'demo' handler key 同名，纯演示无副作用
        self::register('demo', fn () => null);
        // 后续内置任务（清日志等）在此登记
    }

    public static function has(string $key): bool
    {
        self::boot();
        return isset(self::$handlers[$key]);
    }

    // 执行 job：concurrent=1 抢运行锁防重叠；tenant_scope=1 且开启多租户则按租户遍历；写 job_log
    // 注意：分钟级去重锁由调度器 tick 负责，这里只负责「单次执行的并发控制 + 租户范围 + 日志」
    // 返回：executed=是否真正进入执行；status=0成功/1失败/2因禁止并发跳过
    public static function run(object $job): array
    {
        self::boot();
        $key = $job->invoke_target;
        if (!isset(self::$handlers[$key])) {
            return ['executed' => false, 'status' => '1', 'message' => '调用目标未注册: ' . $key];
        }
        $fn = self::$handlers[$key];

        // concurrent: '1' 禁止并发 → 抢 job 运行锁，上次未结束则跳过；'0' 允许并发 → 不抢
        $runLockKey = null;
        $runLockToken = null;
        if (($job->concurrent ?? '1') === '1') {
            $runLockKey = 'qadmin:lock:cron:running:' . $job->job_id;
            $runLockToken = DistributedLock::tryAcquire($runLockKey, self::RUN_LOCK_TTL_MS);
            if ($runLockToken === null) {
                return ['executed' => false, 'status' => '2', 'message' => '任务仍在运行，已按禁止并发策略跳过'];
            }
        }

        $start = microtime(true);
        $status = '0';
        $exception = '';
        $message = '执行成功';
        try {
            // tenant_scope='1' 按租户遍历执行（等价芋道 @TenantJob）；seed 库无该列时 ?? '0' 退化为系统级
            $runner = function () use ($job, $fn) {
                if (($job->tenant_scope ?? '0') === '1' && TenantContext::isEnabled()) {
                    foreach (TenantService::getTenantIdList() as $tenantId) {
                        TenantContext::runWithTenant($tenantId, $fn);
                    }
                } else {
                    TenantContext::runIgnore($fn);
                }
            };
            if (($job->tenant_scope ?? '0') === '1' && TenantContext::isEnabled()) {
                $runner();
            } elseif (($job->concurrent ?? '1') === '0') {
                Timer::add(0.001, function () use ($runner) {
                    TenantContext::runIgnore(function () use ($runner) {
                        try {
                            $runner();
                        } catch (\Throwable $e) {
                            Logger::error('job', $e->getTraceAsString());
                        }
                    });
                }, [], false);
            } elseif ($runLockKey !== null && $runLockToken !== null) {
                $timerId = Timer::add(max(self::RUN_LOCK_TTL_MS / 3000, 1), function () use ($runLockKey, $runLockToken, &$timerId) {
                    try {
                        if (!DistributedLock::renew($runLockKey, $runLockToken, self::RUN_LOCK_TTL_MS) && $timerId !== null) {
                            Timer::del($timerId);
                            $timerId = null;
                        }
                    } catch (\Throwable $e) {
                        Logger::error('job', $e->getTraceAsString());
                        if ($timerId !== null) {
                            Timer::del($timerId);
                            $timerId = null;
                        }
                    }
                });
                try {
                    $runner();
                } finally {
                    if ($timerId !== null) {
                        Timer::del($timerId);
                    }
                }
            } else {
                $runner();
            }
        } catch (\Throwable $e) {
            $status = '1';
            $exception = $e->getMessage();
            $message = '执行失败';
            Logger::error('job', $e->getTraceAsString());
        } finally {
            if ($runLockKey !== null && $runLockToken !== null) {
                DistributedLock::release($runLockKey, $runLockToken);
            }
        }

        $ms = (int) round((microtime(true) - $start) * 1000);
        try {
            Db::table('mon_job_log')->insert([
                'job_name' => $job->job_name,
                'job_group' => $job->job_group,
                'invoke_target' => $job->invoke_target,
                'job_message' => "{$message}，耗时 {$ms}ms",
                'status' => $status,
                'exception_info' => $exception,
                'create_time' => gmdate('Y-m-d H:i:s'),
            ]);
        } catch (\Throwable $e) {
            Logger::error('job', $e->getTraceAsString());
        }
        return ['executed' => true, 'status' => $status, 'message' => $message];
    }
}
