<?php

namespace app\common;

// ClickHouse HTTP 客户端（curl 走 8123 HTTP 接口，零 native 依赖，对齐 NestJS shared/clickhouse.service.ts）
// 与 NestJS 一致：CH 弱依赖化，未就绪/查询失败/超时一律抛 ClickHouseUnavailableException（filter 映射 503），
// 不伪装空/0。就绪探测 SELECT 1；探活失败后允许 30s 后下一次调用重探（单向恢复）
//
// 参数化：ClickHouse HTTP 用 URL 上的 param_<name>=value 配合 SQL 内 {name:Type} 占位（对齐 NestJS query_params）
// 认证：X-ClickHouse-User / X-ClickHouse-Key 头；库名走 URL database 参数
class ClickHouse
{
    // 统计读超时 8s：CH 仅分析（可丢），故障/过载快速失败降级，不被拖垮
    private const READ_TIMEOUT = 8;
    // 探活超时 5s：不让 CH 故障拖慢首个请求
    private const PROBE_TIMEOUT = 5;
    // 探活失败后的重探间隔（秒）
    private const PROBE_RETRY = 30;

    // 进程内探活缓存：null=未探活，true/false=上次结果；配合 lastProbeAt 控制重探
    private static ?bool $available = null;
    private static int $lastProbeAt = 0;

    // 当前库：dev=qadmin_dev / prod=qadmin
    public static function database(): string
    {
        return Env::clickhouseDatabase();
    }

    private static function baseUrl(): string
    {
        return Env::clickhouseUrl();
    }

    // 就绪探测：SELECT 1 成功置 available；失败记 lastProbeAt，PROBE_RETRY 后下次调用重探
    private static function ensureAvailable(): void
    {
        if (self::$available === true) {
            return;
        }
        if (self::$available === false && (time() - self::$lastProbeAt) < self::PROBE_RETRY) {
            throw new ClickHouseUnavailableException();
        }
        self::$lastProbeAt = time();
        try {
            self::httpPost('SELECT 1', [], self::PROBE_TIMEOUT, false);
            self::$available = true;
        } catch (\Throwable $e) {
            self::$available = false;
            Logger::error('clickhouse', "探活失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            throw new ClickHouseUnavailableException();
        }
    }

    // 查询，返回 array<assoc>。失败/超时记完整堆栈并抛 ClickHouseUnavailableException
    // $params: ['name' => value]，配合 SQL 内 {name:Type} 占位
    public static function query(string $sql, array $params = []): array
    {
        self::ensureAvailable();
        try {
            // FORMAT JSONEachRow：每行一个 JSON 对象（对齐 NestJS format JSONEachRow）
            $body = self::httpPost($sql . ' FORMAT JSONEachRow', $params, self::READ_TIMEOUT, true);
            $rows = [];
            foreach (explode("\n", trim($body)) as $line) {
                if ($line === '') {
                    continue;
                }
                $rows[] = json_decode($line, true);
            }
            return $rows;
        } catch (ClickHouseUnavailableException $e) {
            throw $e;
        } catch (\Throwable $e) {
            Logger::error('clickhouse', "查询失败: " . substr($sql, 0, 200) . " | {$e->getMessage()}\n" . $e->getTraceAsString());
            throw new ClickHouseUnavailableException();
        }
    }

    // 执行 DDL / 无返回值命令。失败抛 ClickHouseUnavailableException（execute-ddl 自行 try 收集错误）
    public static function command(string $sql): void
    {
        self::ensureAvailable();
        try {
            self::httpPost($sql, [], self::READ_TIMEOUT, true);
        } catch (ClickHouseUnavailableException $e) {
            throw $e;
        } catch (\Throwable $e) {
            Logger::error('clickhouse', "命令失败: " . substr($sql, 0, 200) . " | {$e->getMessage()}\n" . $e->getTraceAsString());
            throw new ClickHouseUnavailableException();
        }
    }

    // 批量写入（对齐 NestJS insertAsync）。body = INSERT ... FORMAT JSONEachRow + 每行一个 JSON 对象
    // $async=true 走 async_insert 不等确认（高频写丢 5s 可接受）；shutdown drain 传 false 等落盘
    // 失败记完整堆栈并抛 ClickHouseUnavailableException，由 flush 决定回填保留
    public static function insert(string $table, array $rows, bool $async = true): void
    {
        if (!$rows) {
            return;
        }
        self::ensureAvailable();
        $lines = [];
        foreach ($rows as $row) {
            $lines[] = json_encode($row, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
        }
        $sql = "INSERT INTO $table FORMAT JSONEachRow\n" . implode("\n", $lines);
        // best_effort 让 ISO/带毫秒的时间串都能被 DateTime/DateTime64 解析；async 不等确认
        $settings = ['date_time_input_format' => 'best_effort'];
        if ($async) {
            $settings['async_insert'] = '1';
            $settings['wait_for_async_insert'] = '0';
        }
        try {
            self::httpPost($sql, [], self::READ_TIMEOUT, true, $settings);
        } catch (ClickHouseUnavailableException $e) {
            throw $e;
        } catch (\Throwable $e) {
            Logger::error('clickhouse', "写入失败: $table | {$e->getMessage()}\n" . $e->getTraceAsString());
            throw new ClickHouseUnavailableException();
        }
    }

    // curl POST SQL 到 CH HTTP 接口。$withDb=false 时探活不带库（库可能尚未建）
    // 非 2xx 视为失败（CH 把错误文本放 body），抛出原始错误供上层降级
    // $settings：CH HTTP settings 走 URL query（如 async_insert/date_time_input_format）
    private static function httpPost(string $sql, array $params, int $timeout, bool $withDb, array $settings = []): string
    {
        $query = [];
        if ($withDb) {
            $query['database'] = self::database();
        }        // 参数化：param_<name>=value（值原样传，CH 按占位 {name:Type} 解析）
        foreach ($params as $name => $value) {
            $query['param_' . $name] = is_bool($value) ? ($value ? '1' : '0') : (string) $value;
        }
        // CH settings 直接作为 URL query 项
        foreach ($settings as $name => $value) {
            $query[$name] = (string) $value;
        }
        $url = self::baseUrl() . '/?' . http_build_query($query);

        $ch = curl_init();
        curl_setopt_array($ch, [
            CURLOPT_URL => $url,
            CURLOPT_POST => true,
            CURLOPT_POSTFIELDS => $sql,
            CURLOPT_RETURNTRANSFER => true,
            CURLOPT_CONNECTTIMEOUT => 3,
            CURLOPT_TIMEOUT => $timeout,
            CURLOPT_HTTPHEADER => [
                'X-ClickHouse-User: ' . Env::clickhouseUser(),
                'X-ClickHouse-Key: ' . Env::clickhousePassword(),
                'Content-Type: text/plain; charset=utf-8',
            ],
        ]);
        $body = curl_exec($ch);
        $errno = curl_errno($ch);
        $error = curl_error($ch);
        $status = (int) curl_getinfo($ch, CURLINFO_HTTP_CODE);
        curl_close($ch);

        if ($errno !== 0) {
            throw new \RuntimeException("curl 错误($errno): $error");
        }
        if ($status < 200 || $status >= 300) {
            throw new \RuntimeException("CH HTTP $status: " . substr((string) $body, 0, 300));
        }
        return (string) $body;
    }
}
