<?php

namespace app\biz\proxy_pool;

use support\Redis;
use app\common\ClickHouse;
use app\common\ClickHouseUnavailableException;
use app\common\DistributedLock;
use app\common\Logger;
use app\common\RedisKeys;
use app\modules\system\tenant\TenantContext;

// 代理池 ClickHouse 统计服务（逐行对齐 NestJS proxy_stats_ch.service.ts）
// 走 CH HTTP 客户端实查；CH 不可用时 ClickHouse 抛 ClickHouseUnavailableException，本服务捕获后降级
// （connected:false / 空数组），前端据此显示"统计服务不可用"而非伪装空数据
//
// 写入侧（对齐 NestJS proxy_pool.service.ts 的 ring buffer + @Cron('*/10s') flush）：
// PHP-Workerman 多 worker 常驻、无共享内存，NestJS 的进程内 ring buffer 会被每 worker 各自割裂。
// 故 buffer 落 Redis List（多 worker RPUSH 写），flush 在常驻 cron 进程抢 leader 锁后 LRANGE 批量
// 写 CH，成功 LTRIM 删除、失败保留（不丢不重）。CH 不可用时 insert 抛异常，flush 捕获后 buffer 原样保留
class ProxyStatsChService
{
    private static function query(string $sql, array $params = []): array
    {
        if (TenantContext::isEnabled() && !TenantContext::isIgnore()) {
            $sql = str_replace('WHERE ', 'WHERE tenant_id = {tenantId:UInt32} AND ', $sql);
            $params['tenantId'] = ProxyTenant::id();
        }
        return ClickHouse::query($sql, $params);
    }
    // ========== 写入：buffer 入口（HTTP worker 调用，RPUSH 到 Redis List）==========

    // 记录一条请求级明细（健康/质量探测点调用）。ring 风格 entry {t,pid,ctx,ok,ms,et} 对齐 NestJS requestLogRing
    public static function recordRequestLog(int $proxyId, string $ctx, bool $ok, int $latencyMs, ?string $errorType): void
    {
        try {
            $entry = json_encode([
                'tid' => ProxyTenant::id(),
                't' => (int) (microtime(true) * 1000),
                'pid' => $proxyId,
                'ctx' => $ctx,
                'ok' => $ok ? 1 : 0,
                'ms' => $latencyMs,
                'et' => $ok ? 'ok' : ($errorType ?: 'other'),
            ], JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
            Redis::rPush(RedisKeys::PROXY_CH_REQUEST_BUFFER, $entry);
            // 容量保护：只留最近 MAX 条（多 worker 写，超量丢最旧）
            Redis::lTrim(RedisKeys::PROXY_CH_REQUEST_BUFFER, -RedisKeys::PROXY_CH_REQUEST_BUFFER_MAX, -1);
        } catch (\Throwable $e) {
            // 非热路径补充记录，失败打全堆栈后忽略，不影响探测主流程
            Logger::error('proxy_stats_ch', "请求日志入 buffer 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
    }

    // 记录一条代理切换事件（留入口；本端无数据面转发，主要由路由后端写，这里对齐契约保留）
    // $event：proxyIdFrom/proxyIdTo/contextKey/switchSource/channelId/channelKeyId/reason/detail
    public static function recordProxySwitch(array $event): void
    {
        try {
            $now = microtime(true);
            $eventTime = gmdate('Y-m-d H:i:s', (int) $now) . sprintf('.%03d', (int) (($now - (int) $now) * 1000));
            $entry = json_encode([
                'tenantId' => ProxyTenant::id(),
                'eventTime' => $eventTime,
                'proxyIdFrom' => (int) ($event['proxyIdFrom'] ?? 0),
                'proxyIdTo' => (int) ($event['proxyIdTo'] ?? 0),
                'contextKey' => (string) ($event['contextKey'] ?? ''),
                'switchSource' => (string) ($event['switchSource'] ?? ''),
                'channelId' => (int) ($event['channelId'] ?? 0),
                'channelKeyId' => (int) ($event['channelKeyId'] ?? 0),
                'reason' => (string) ($event['reason'] ?? ''),
                'detail' => (string) ($event['detail'] ?? ''),
            ], JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
            Redis::rPush(RedisKeys::PROXY_CH_SWITCH_BUFFER, $entry);
            Redis::lTrim(RedisKeys::PROXY_CH_SWITCH_BUFFER, -RedisKeys::PROXY_CH_SWITCH_BUFFER_MAX, -1);
        } catch (\Throwable $e) {
            Logger::error('proxy_stats_ch', "切换日志入 buffer 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
    }

    // ========== 写入：CH 批量写（行字段逐字对齐 NestJS insertRequestLogs/insertSwitchLogs）==========

    // ring 风格 entries -> biz_proxy_request_log 行
    public static function insertRequestLogs(array $entries): void
    {
        if (!$entries) {
            return;
        }
        $rows = [];
        foreach ($entries as $e) {
            $rows[] = [
                'tenant_id' => (int) ($e['tid'] ?? 0),
                'event_time' => gmdate('Y-m-d H:i:s', (int) (($e['t'] ?? 0) / 1000)),
                'proxy_id' => (int) ($e['pid'] ?? 0),
                'context_key' => (string) ($e['ctx'] ?? ''),
                'success' => (int) ($e['ok'] ?? 0),
                'latency_ms' => (int) ($e['ms'] ?? 0),
                'error_type' => ((int) ($e['ok'] ?? 0) === 1) ? 'ok' : (string) ($e['et'] ?? 'other'),
            ];
        }
        ClickHouse::insert('biz_proxy_request_log', $rows);
    }

    // switch entries -> biz_proxy_switch_log 行
    public static function insertSwitchLogs(array $entries): void
    {
        if (!$entries) {
            return;
        }
        $rows = [];
        foreach ($entries as $e) {
            $rows[] = [
                'tenant_id' => (int) ($e['tenantId'] ?? 0),
                'event_time' => (string) ($e['eventTime'] ?? gmdate('Y-m-d H:i:s')),
                'proxy_id_from' => (int) ($e['proxyIdFrom'] ?? 0),
                'proxy_id_to' => (int) ($e['proxyIdTo'] ?? 0),
                'context_key' => (string) ($e['contextKey'] ?? ''),
                'switch_source' => (string) ($e['switchSource'] ?? ''),
                'channel_id' => (int) ($e['channelId'] ?? 0),
                'channel_key_id' => (int) ($e['channelKeyId'] ?? 0),
                'reason' => (string) ($e['reason'] ?? ''),
                'detail' => (string) ($e['detail'] ?? ''),
            ];
        }
        ClickHouse::insert('biz_proxy_switch_log', $rows);
    }

    // ========== 写入：flush（常驻 cron 进程每 10s 抢 leader 锁调用，对齐 NestJS @Cron('*/10s')）==========

    // 抢 flush 锁后批量写 CH：成功 LTRIM 删除已写、失败保留（buffer 不丢）。CH 不可用时 insert 抛异常被捕获，整批保留
    public static function flushToClickHouse(): void
    {
        $token = DistributedLock::tryAcquire(RedisKeys::PROXY_CH_FLUSH_LOCK, 30000);
        if ($token === null) {
            return;
        }
        try {
            self::flushBuffer(RedisKeys::PROXY_CH_REQUEST_BUFFER, fn ($entries) => self::insertRequestLogs($entries), '请求日志');
            self::flushBuffer(RedisKeys::PROXY_CH_SWITCH_BUFFER, fn ($entries) => self::insertSwitchLogs($entries), '切换日志');
        } finally {
            DistributedLock::release(RedisKeys::PROXY_CH_FLUSH_LOCK, $token);
        }
    }

    // 单个 buffer flush：LRANGE 取出一批 -> insert -> 成功 LTRIM 删除头部 N 条；CH 不可用/解析失败则保留整批
    private static function flushBuffer(string $key, callable $insert, string $label): void
    {
        $batch = RedisKeys::PROXY_CH_FLUSH_BATCH;
        $raw = Redis::lRange($key, 0, $batch - 1);
        if (!$raw) {
            return;
        }
        $entries = [];
        foreach ($raw as $line) {
            $decoded = json_decode($line, true);
            if (is_array($decoded)) {
                $entries[] = $decoded;
            }
        }
        try {
            $insert($entries);
            // 写成功，移除已处理的头部 count($raw) 条（期间新 RPUSH 在尾部，不受影响）
            Redis::lTrim($key, count($raw), -1);
        } catch (ClickHouseUnavailableException $e) {
            Logger::warning('proxy_stats_ch', "{$label} flush 降级，保留 " . count($raw) . " 条待重试: {$e->getMessage()}");
        } catch (\Throwable $e) {
            Logger::error('proxy_stats_ch', "{$label} flush 异常，保留 " . count($raw) . " 条: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
    }

    // ========== 查询 ==========

    // 时间范围 -> CH INTERVAL 字面量
    private static function resolveTimeRange(string $timeRange): string
    {
        $map = ['1h' => '1 HOUR', '6h' => '6 HOUR', '24h' => '24 HOUR', '7d' => '7 DAY', '30d' => '30 DAY'];
        return $map[$timeRange] ?? '1 HOUR';
    }

    // 1h/6h -> 分钟，24h -> 5分钟，7d/30d -> 小时
    private static function resolveTimeBucket(string $timeRange): string
    {
        if ($timeRange === '7d' || $timeRange === '30d') {
            return 'toStartOfHour(event_time)';
        }
        if ($timeRange === '24h') {
            return 'toStartOfFiveMinutes(event_time)';
        }
        return 'toStartOfMinute(event_time)';
    }

    // GET /proxy/stats/dashboard
    public static function queryDashboard(string $timeRange): array
    {
        try {
            $interval = self::resolveTimeRange($timeRange);
            return [
                'connected' => true,
                'errorStats' => self::queryErrorStats($interval),
                'latencyTrend' => self::queryLatencyTrendGlobal($interval, $timeRange),
                'trafficDist' => self::queryTrafficDist($interval),
                'summary' => self::querySummary($interval),
            ];
        } catch (ClickHouseUnavailableException $e) {
            Logger::warning('proxy_stats_ch', "dashboard 降级: {$e->getMessage()}");
            return [
                'connected' => false,
                'errorStats' => ['byProxy' => [], 'byContext' => []],
                'latencyTrend' => [],
                'trafficDist' => [],
                'summary' => ['total' => '0', 'success' => '0', 'avg_latency' => '0'],
            ];
        }
    }

    private static function queryErrorStats(string $interval): array
    {
        $byProxy = self::query(
            "SELECT proxy_id, error_type, count() AS cnt FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL $interval AND success = 0 GROUP BY proxy_id, error_type ORDER BY proxy_id"
        );
        $byContext = self::query(
            "SELECT context_key, error_type, count() AS cnt FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL $interval AND success = 0 GROUP BY context_key, error_type ORDER BY context_key"
        );
        return ['byProxy' => $byProxy, 'byContext' => $byContext];
    }

    private static function queryLatencyTrendGlobal(string $interval, string $timeRange): array
    {
        $bucket = self::resolveTimeBucket($timeRange);
        return self::query(
            "SELECT $bucket AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL $interval GROUP BY minute ORDER BY minute"
        );
    }

    private static function queryTrafficDist(string $interval): array
    {
        return self::query(
            "SELECT proxy_id, count() AS requests FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL $interval GROUP BY proxy_id ORDER BY requests DESC"
        );
    }

    private static function querySummary(string $interval): array
    {
        $rows = self::query(
            "SELECT count() AS total, countIf(success = 1) AS success, avg(latency_ms) AS avg_latency FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL $interval"
        );
        return $rows[0] ?? ['total' => '0', 'success' => '0', 'avg_latency' => '0'];
    }

    // GET /proxy/{id}/latency-trend
    public static function queryLatencyTrend(int $proxyId, string $timeRange, ?string $contextKey): array
    {
        try {
            $interval = self::resolveTimeRange($timeRange);
            $bucket = self::resolveTimeBucket($timeRange);
            $ctxFilter = $contextKey ? 'AND context_key = {contextKey:String}' : '';
            $params = ['proxyId' => $proxyId];
            if ($contextKey) {
                $params['contextKey'] = $contextKey;
            }
            return self::query(
                "SELECT $bucket AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL $interval $ctxFilter GROUP BY minute ORDER BY minute",
                $params
            );
        } catch (ClickHouseUnavailableException $e) {
            Logger::warning('proxy_stats_ch', "latency-trend 降级: {$e->getMessage()}");
            return [];
        }
    }

    // GET /proxy/{id}/context-history
    public static function queryContextHistory(int $proxyId, string $timeRange): array
    {
        try {
            $interval = self::resolveTimeRange($timeRange);
            return self::query(
                "SELECT context_key, count() AS requests, countIf(success = 1) / count() AS success_rate, avg(latency_ms) AS avg_latency, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL $interval GROUP BY context_key",
                ['proxyId' => $proxyId]
            );
        } catch (ClickHouseUnavailableException $e) {
            Logger::warning('proxy_stats_ch', "context-history 降级: {$e->getMessage()}");
            return [];
        }
    }

    // GET /proxy/stats/switch-logs
    public static function querySwitchLogs(array $params): array
    {
        try {
            $conditions = ['1 = 1'];
            $queryParams = ['limit' => $params['limit'], 'offset' => $params['offset']];
            if (!empty($params['proxyId'])) {
                $conditions[] = '(proxy_id_from = {proxyId:UInt32} OR proxy_id_to = {proxyId:UInt32})';
                $queryParams['proxyId'] = $params['proxyId'];
            }
            if (!empty($params['switchSource'])) {
                $conditions[] = 'switch_source = {switchSource:String}';
                $queryParams['switchSource'] = $params['switchSource'];
            }
            if (!empty($params['contextKey'])) {
                $conditions[] = 'context_key = {contextKey:String}';
                $queryParams['contextKey'] = $params['contextKey'];
            }
            $where = implode(' AND ', $conditions);
            $rows = self::query(
                "SELECT event_time, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, channel_key_id, reason, detail FROM biz_proxy_switch_log WHERE $where ORDER BY event_time DESC LIMIT {limit:UInt32} OFFSET {offset:UInt32}",
                $queryParams
            );
            $countRows = self::query("SELECT count() AS cnt FROM biz_proxy_switch_log WHERE $where", $queryParams);
            return ['connected' => true, 'rows' => $rows, 'total' => (int) ($countRows[0]['cnt'] ?? 0)];
        } catch (ClickHouseUnavailableException $e) {
            Logger::warning('proxy_stats_ch', "switch-logs 降级: {$e->getMessage()}");
            return ['connected' => false, 'rows' => [], 'total' => 0];
        }
    }
}
