<?php

namespace app\modules\monitor\dashboard;

use support\Db;
use app\common\Logger;
use app\modules\monitor\cache\CacheService;
use app\modules\monitor\server\ServerService;
use app\modules\monitor\worker\WorkerService;

// 仪表盘聚合服务（对齐 NestJS mon_dashboard.controller getAll + mon_dashboard.service / server_py get_dashboard）
// 单接口聚合 server/mysql/redis/clickhouse/process/cluster，逐子系统容错降级：
// 任一子系统异常返回 fallback + echo 完整堆栈，不拖垮整个面板（对齐 NestJS safe()）
//
// 复用本端既有逻辑，零重复：
//   server  -> ServerService 各分项（getCpu/getMem/getSys/getSysFiles/getNode）
//   redis   -> CacheService::overview()（DBSIZE+INFO+命中统计，与 dashboard.redis 同口径）
//   cluster -> WorkerService::metrics()（在线 worker 聚合 {workers,metrics,slots}）
// 仅 mysql 状态、process（本进程）、clickhouse（固定降级）为本服务自有
class DashboardService
{
    // GET /monitor/dashboard：全量聚合
    public static function getAll(): array
    {
        // server 段五个分项各自降级（对齐 NestJS：单分项异常不影响其余）
        $server = [
            'cpu' => self::safe(fn () => ServerService::getCpu(), [], 'cpu'),
            'mem' => self::safe(fn () => ServerService::getMem(), [], 'mem'),
            'sys' => self::safe(fn () => ServerService::getSys(), [], 'sys'),
            'sysFiles' => self::safe(fn () => ServerService::getSysFiles(), [], 'sysFiles'),
            'node' => self::safe(fn () => ServerService::getNode(), [], 'node'),
        ];

        return [
            'server' => $server,
            'mysql' => self::safe(fn () => self::getMysqlStatus(), [], 'mysql'),
            'redis' => self::safe(fn () => CacheService::overview(), ['info' => [], 'commandStats' => [], 'dbSize' => 0], 'redis'),
            'clickhouse' => self::safe(fn () => self::getClickhouseOverview(), self::clickhouseFallback(), 'clickhouse'),
            'process' => self::safe(fn () => self::getProcessInfo(), [], 'process'),
            'cluster' => self::safe(fn () => WorkerService::metrics(), ['workers' => [], 'metrics' => [], 'slots' => []], 'cluster'),
        ];
    }

    // 子系统采集包装：异常返回 fallback + echo 完整堆栈（对齐 NestJS safe / py traceback.print_exc）
    private static function safe(callable $fn, $fallback, string $label)
    {
        try {
            return $fn();
        } catch (\Throwable $e) {
            Logger::error('dashboard', "{$label} 采集失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            return $fallback;
        }
    }

    // ========== MySQL 状态 ==========

    // MySQL 状态（VERSION + SHOW STATUS/VARIABLES + information_schema 表数，对齐 NestJS getMysqlStatus）
    private static function getMysqlStatus(): array
    {
        $versionRows = Db::select('SELECT VERSION() AS version');
        $version = $versionRows[0]->version ?? 'Unknown';

        // 一次 SHOW GLOBAL STATUS 取多个计数（对齐 py 批量 WHERE IN）
        $statusRows = Db::select(
            "SHOW GLOBAL STATUS WHERE Variable_name IN "
            . "('Uptime','Threads_connected','Threads_running','Questions','Slow_queries')"
        );
        $status = [];
        foreach ($statusRows as $row) {
            $arr = (array) $row;
            $status[$arr['Variable_name']] = (int) $arr['Value'];
        }

        $maxConnRows = Db::select("SHOW VARIABLES LIKE 'max_connections'");
        $maxConnections = isset($maxConnRows[0]) ? (int) ((array) $maxConnRows[0])['Value'] : 0;

        $tableCountRows = Db::select(
            'SELECT COUNT(*) AS count FROM information_schema.tables WHERE table_schema = DATABASE()'
        );
        $tableCount = (int) ($tableCountRows[0]->count ?? 0);

        $uptimeSeconds = $status['Uptime'] ?? 0;
        $days = intdiv($uptimeSeconds, 86400);
        $hours = intdiv($uptimeSeconds % 86400, 3600);
        $minutes = intdiv($uptimeSeconds % 3600, 60);

        return [
            'version' => (string) $version,
            'uptime' => "{$days}天{$hours}小时{$minutes}分钟",
            'uptimeSeconds' => $uptimeSeconds,
            'connections' => $status['Threads_connected'] ?? 0,
            'maxConnections' => $maxConnections,
            'threadsRunning' => $status['Threads_running'] ?? 0,
            'queries' => $status['Questions'] ?? 0,
            'slowQueries' => $status['Slow_queries'] ?? 0,
            'tableCount' => $tableCount,
        ];
    }

    // ========== Process（本进程）==========

    // 本进程信息（PHP 无 heap/gc 概念，rss 取 memory_get_usage(true)，对齐 py get_process_info 字段）
    private static function getProcessInfo(): array
    {
        $rss = memory_get_usage(true);
        return [
            'memoryRss' => $rss,
            'heapUsed' => $rss,
            'heapTotal' => $rss,
            'heapSys' => memory_get_peak_usage(true),
            'numGoroutine' => 0,
            'numGC' => 0,
            'gcPauseTotal' => 0,
            'uptime' => ServerService::uptimeSeconds(),
        ];
    }

    // ========== ClickHouse（HTTP 客户端实查，弱依赖降级）==========

    // 走 ClickhouseService::getOverview()：CH 可用返回真实概览，不可用其内部已 try 降级 connected:false
    private static function getClickhouseOverview(): array
    {
        return \app\modules\monitor\clickhouse\ClickhouseService::getOverview();
    }

    // CH 降级槽位（connected=false，对齐 NestJS clickhouse fallback 字段）
    private static function clickhouseFallback(): array
    {
        return [
            'connected' => false,
            'version' => '',
            'database' => '',
            'uptime' => '',
            'tableCount' => 0,
            'totalRows' => 0,
            'totalBytes' => 0,
            'topTables' => [],
        ];
    }
}
