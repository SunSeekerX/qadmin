<?php

namespace app\process;

use Workerman\Worker;
use Workerman\Timer;
use support\Db;
use support\Redis;
use Cron\CronExpression;
use app\common\Logger;
use app\common\RedisKeys;
use app\modules\monitor\job\JobHandlers;

// 定时任务调度器（plan A：替代 NestJS Bull）。每分钟 tick，到点的 job 抢分布式锁执行
//
// 跨端 exactly-once 协议（与 NestJS 改造后共用）：
//   分钟锁 key = qadmin:lock:cron:{jobId}:{unixMinute}，SET NX PX 90000，赢家执行一次，不释放靠 TTL 过期
//   所有后端每分钟都 tick，但同一 job 同一分钟只有一个后端抢到锁 → 跨语言恰好执行一次
//
// 执行交 JobHandlers::run，由其处理 concurrent(禁止并发抢运行锁) 与 tenant_scope(按租户遍历) + 写 job_log
class JobScheduler
{
    private const WINDOW_TTL_MS = 90000;
    private const LANG = 'php';

    public function onWorkerStart(Worker $worker): void
    {
        JobHandlers::boot();
        Timer::add(60, fn () => $this->safe(fn () => $this->tick()));
        Logger::info('job', '调度器启动');
    }

    private function tick(): void
    {
        $now = time();
        $minute = intdiv($now, 60);
        $jobs = Db::table('sys_job')->where('status', '0')->get();
        foreach ($jobs as $job) {
            $policy = (string) ($job->misfire_policy ?? '3');
            $minutes = $this->dueMinuteBuckets((string) $job->job_id, $job->cron_expression, $minute, $policy);
            if (!$minutes) {
                continue;
            }
            if (!JobHandlers::has($job->invoke_target)) {
                continue; // 本端未实现该 handler，交给实现了的后端
            }
            foreach ($minutes as $bucket) {
                // 分钟锁：同一 job 同一分钟全集群只一个后端执行（key 用 job_id 与各后端一致）
                $lockKey = RedisKeys::cronLock((string) $job->job_id) . ':' . $bucket;
                if (!Redis::set($lockKey, '1', 'NX', 'PX', self::WINDOW_TTL_MS)) {
                    continue;
                }
                JobHandlers::run($job);
            }
            Redis::set(RedisKeys::cronLastTickMinute(self::LANG, (string) $job->job_id), (string) $minute);
        }
    }

    // 返回本轮应执行的 minute buckets：
    // misfire=3 放弃：仅当前分钟
    // misfire=2 执行一次：若上轮到本轮之间错过过至少一次，仅补最近一个错过窗口；否则跑当前分钟
    // misfire=1 立即执行：补齐自上轮 tick 以来所有错过窗口，再跑当前分钟
    private function dueMinuteBuckets(string $jobId, ?string $expr, int $currentMinute, string $policy): array
    {
        if (!$expr) {
            return [];
        }
        $parts = preg_split('/\s+/', trim($expr));
        if (count($parts) >= 6) {
            $parts = array_slice($parts, 1, 5);
        }
        $expr = implode(' ', array_map(fn ($p) => $p === '?' ? '*' : $p, $parts));
        try {
            $tz = new \DateTimeZone(\app\common\Env::bizTimezone());
            $stored = Redis::get(RedisKeys::cronLastTickMinute(self::LANG, $jobId));
            $lastTickMinute = is_numeric($stored) ? (int) $stored : null;
            $startMinute = $lastTickMinute === null ? $currentMinute : max($lastTickMinute + 1, 0);
            $missed = [];
            for ($bucket = $startMinute; $bucket < $currentMinute; $bucket++) {
                $dt = (new \DateTime('@' . ($bucket * 60 + 59)))->setTimezone($tz);
                if ((new CronExpression($expr))->isDue($dt)) {
                    $missed[] = $bucket;
                }
            }
            $currentDue = (new CronExpression($expr))->isDue((new \DateTime('@' . ($currentMinute * 60 + 59)))->setTimezone($tz));
            return match ($policy) {
                '1' => array_values(array_unique(array_merge($missed, $currentDue ? [$currentMinute] : []))),
                '2' => $missed ? [end($missed)] : ($currentDue ? [$currentMinute] : []),
                default => $currentDue ? [$currentMinute] : [],
            };
        } catch (\Throwable $e) {
            Logger::warning('job', "cron 解析失败 {$expr}: {$e->getMessage()}");
            return [];
        }
    }

    private function safe(callable $fn): void
    {
        try {
            $fn();
        } catch (\Throwable $e) {
            Logger::error('job', "调度异常: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
    }
}
