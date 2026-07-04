<?php

namespace app\process;

use Workerman\Worker;
use Workerman\Timer;
use app\biz\proxy_pool\ProxyStatsChService;
use app\common\Logger;

// 代理统计 ClickHouse flush 常驻进程（独立于健康检查 cron）
// 为什么独立：CH 写入 buffer 是 PHP 自己的 Redis key（qadmin:proxy:ch_*_buffer，他端不会帮排空），
//   而手动健康检查/质量检查走 HTTP 路径无条件往 buffer 写——因此 flush 必须无条件常驻运行，
//   不能挂在仅 DISABLE_CRON=false 才启动的 ProxyHealthCron 上（否则别端接管 cron、本端 DISABLE_CRON=true 时日志永久积压）。
// 对齐 NestJS @Cron('*/10s') flushProxyStatsToClickHouse：独立定时，与健康检查配置无关。
// count=1：本节点单进程 flush 自己的 buffer 即可（buffer 是本端 Redis key，无需跨节点 leader 选举）。
class ProxyStatsFlush
{
    public function onWorkerStart(Worker $worker): void
    {
        // 每 10s 批量把 buffer 写 CH（CH 不可用时 buffer 保留，下次重试）
        Timer::add(10, function () {
            try {
                ProxyStatsChService::flushToClickHouse();
            } catch (\Throwable $e) {
                Logger::error('proxy', "CH flush 调度异常: {$e->getMessage()}\n" . $e->getTraceAsString());
            }
        });
        Logger::info('proxy', '代理统计 CH flush 进程启动');
    }

    // 关停尽量 drain：再 flush 一次把残余 buffer 写 CH（buffer 在 Redis，即便丢这次下个实例也会接着 flush）
    public function onWorkerStop(Worker $worker): void
    {
        try {
            ProxyStatsChService::flushToClickHouse();
        } catch (\Throwable $e) {
            Logger::error('proxy', "关停 CH flush 异常: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
    }
}
