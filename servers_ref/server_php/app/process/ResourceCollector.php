<?php

namespace app\process;

use Workerman\Worker;
use Workerman\Timer;
use app\common\RedisKeys;
use app\common\DistributedLock;
use app\common\Logger;

use app\modules\monitor\resource\ResourceService;

// 资源采集器（对齐 NestJS mon_resource_monitor.service.ts）
// Redis 内存：每小时抢分布式锁采集一条快照（LPUSH + LTRIM）；表大小：每 6 小时抢锁采集一批快照
// 锁名/锁 key 与 NestJS trackWithLock 一致（cronTrackerLock 生成 qadmin:lock:cron:tracker:{name}），跨端恰好执行一次
// 冷启动：Redis 内存 List 为空时立即采一条（不抢锁，对齐 NestJS warm），保证监控页不空窗
class ResourceCollector
{
    private const REDIS_MEM_INTERVAL = 3600;     // Redis 内存采集 1 小时（对齐 NestJS collectRedisMemory）
    private const TABLE_SIZE_INTERVAL = 21600;   // 表大小采集 6 小时（对齐 NestJS collectTableSizes）
    private const STARTUP_DELAY = 15;            // 启动延迟，避开 worker 注册抖动
    private const LOCK_TTL_MS = 120000;         // 资源锁 TTL（对齐 NestJS trackWithLock 120_000）

    // 锁名：与 NestJS trackWithLock('resource.collectRedisMemory'/'resource.collectTableSizes') 一致
    private const REDIS_MEM_LOCK_NAME = 'resource.collectRedisMemory';
    private const TABLE_SIZE_LOCK_NAME = 'resource.collectTableSizes';

    public function onWorkerStart(Worker $worker): void
    {
        // 冷启动 warm：不抢锁，仅在 Redis 内存 List 为空时补一条
        $this->safe(fn () => ResourceService::warmRedisMemorySnapshot());

        // 延迟后开始周期采集
        Timer::add(self::STARTUP_DELAY, function () {
            $this->safe(fn () => $this->collectRedisMemory());
            $this->safe(fn () => $this->collectTableSizes());
            Timer::add(self::REDIS_MEM_INTERVAL, fn () => $this->safe(fn () => $this->collectRedisMemory()));
            Timer::add(self::TABLE_SIZE_INTERVAL, fn () => $this->safe(fn () => $this->collectTableSizes()));
        }, [], false);

        Logger::info('resource', '采集器启动');
    }

    // 抢锁采集一条 redis 内存快照；抢不到静默跳过（其他后端正在采集）
    private function collectRedisMemory(): void
    {
        DistributedLock::withLock(
            RedisKeys::cronTrackerLock(self::REDIS_MEM_LOCK_NAME),
            fn () => ResourceService::sampleRedisMemorySnapshot(),
            self::LOCK_TTL_MS
        );
    }

    // 抢锁采集一批表大小快照；抢不到静默跳过（其他后端正在采集）
    private function collectTableSizes(): void
    {
        DistributedLock::withLock(
            RedisKeys::cronTrackerLock(self::TABLE_SIZE_LOCK_NAME),
            fn () => ResourceService::collectTableSizes(),
            self::LOCK_TTL_MS
        );
    }

    // 后台任务包裹：打印完整堆栈后吞掉，绝不让 timer 挂掉
    private function safe(callable $fn): void
    {
        try {
            $fn();
        } catch (\Throwable $e) {
            Logger::error('resource', "后台任务异常: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
    }
}
