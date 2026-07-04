<?php

namespace app\process;

use Workerman\Worker;
use Workerman\Timer;
use app\biz\proxy_pool\ProxyHealthService;
use app\biz\proxy_pool\ProxyPoolService;
use app\common\Logger;

// 代理健康检查调度（对齐 NestJS ProxyHealthService '0 */2'、Go 120s、Py 偶数分钟）
// 每分钟 tick，偶数分钟才真正执行；cronEnabled 开启时抢 leader 锁（health_check_lock），
// 全集群同窗口只一个后端执行（NestJS/Go/Rust/Py/PHP 共用同一锁 key）
//
// 启动时还负责 Redis 镜像 seed-if-absent（configs 为空则从 MySQL 重建），与各后端共享 seed 锁幂等
// 注：ClickHouse 写入 buffer 的 flush 已拆到独立常驻进程 ProxyStatsFlush（不受 DISABLE_CRON 控制），见 config/process.php
class ProxyHealthCron
{
    public function onWorkerStart(Worker $worker): void
    {
        // 启动 seed：Redis configs 为空则种子（抢锁幂等，多后端只一个真种子）
        try {
            ProxyPoolService::ensureRedisStateSeeded();
        } catch (\Throwable $e) {
            Logger::error('proxy', "启动种子失败: {$e->getMessage()}\n" . $e->getTraceAsString());
        }

        Timer::add(60, function () {
            // 偶数分钟触发（近似每 2 分钟，对齐 NestJS @Cron('0 */2 * * * *') UTC）；进程恒 UTC，分钟取 UTC 与 NestJS 一致
            if ((int) date('i') % 2 !== 0) {
                return;
            }
            try {
                ProxyHealthService::cronCheckAllProxies();
            } catch (\Throwable $e) {
                Logger::error('proxy', "健康检查调度异常: {$e->getMessage()}\n" . $e->getTraceAsString());
            }
        });
        Logger::info('proxy', '健康检查调度启动');
    }
}
