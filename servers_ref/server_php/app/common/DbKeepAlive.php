<?php

namespace app\common;

use Webman\Bootstrap;
use Workerman\Worker;
use Workerman\Timer;
use support\Db;

// 常驻 worker 下定期 ping MySQL，防 wait_timeout 闲置断开（"server has gone away"）
// illuminate 对丢失连接的查询本身会自动重连一次，这里再加保活 + 显式重连兜底
class DbKeepAlive implements Bootstrap
{
    public static function start(?Worker $worker): void
    {
        Timer::add(50, function () {
            try {
                Db::select('SELECT 1');
            } catch (\Throwable $e) {
                Logger::warning('db-keepalive', $e->getMessage());
                try {
                    Db::connection()->reconnect();
                } catch (\Throwable $e2) {
                    Logger::error('db-keepalive', (string) $e2);
                }
            }
        });
    }
}
