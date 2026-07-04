<?php

namespace app\modules\monitor\resource;

use support\Db;
use support\Redis;
use app\common\Logger;
use app\common\RedisKeys;

// 资源监控服务（逐行对齐 Go monitor_service.go 的 resource 段）
// 读端：表大小（快照优先，无快照回退实时 information_schema）+ redis 内存（读快照 List）
// 采样写入 sampleRedisMemorySnapshot 供 ResourceCollector 与冷启动 warm 复用
class ResourceService
{
    private const SAMPLE_SIZE = 2000;  // 单次采样键数上限（对齐 NestJS sampleSize）
    private const TOP_N = 50;          // topKeys 上限（对齐 NestJS topN）
    private const PREFIX_TOP_N = 30;   // prefixStats 上限（对齐 NestJS prefixStats slice 30）

    // ========== 表大小 ==========

    // GET /monitor/resource/table-sizes：最新快照集；无快照回退实时（不带 snapshotAt）
    public static function getLatestTableSizes(): array
    {
        try {
            $maxRows = Db::select('SELECT MAX(snapshot_at) AS maxAt FROM sys_table_size_snapshot');
            $maxAt = $maxRows[0]->maxAt ?? null;
            if ($maxAt !== null) {
                $rows = Db::select(
                    'SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows,
                            data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb
                     FROM sys_table_size_snapshot
                     WHERE snapshot_at = ?
                     ORDER BY CAST(data_size_mb AS DECIMAL(12,2)) DESC, table_name ASC',
                    [$maxAt]
                );
                if ($rows) {
                    return array_map(fn ($r) => [
                        'snapshotAt' => self::toIso($r->snapshotAt),
                        'tableName' => (string) $r->tableName,
                        'tableRows' => (string) $r->tableRows,
                        'dataSizeMb' => (string) $r->dataSizeMb,
                        'indexSizeMb' => (string) $r->indexSizeMb,
                    ], $rows);
                }
            }
        } catch (\Throwable $e) {
            Logger::error('resource', "查询最新表大小快照失败: {$e->getMessage()}\n" . $e->getTraceAsString());
        }

        // 回退：实时 information_schema，按 DATA_LENGTH 降序，不带 snapshotAt
        try {
            $tables = Db::select(
                'SELECT TABLE_NAME AS tableName, DATA_LENGTH AS dataLength, INDEX_LENGTH AS indexLength, TABLE_ROWS AS tableRows
                 FROM information_schema.TABLES
                 WHERE TABLE_SCHEMA = DATABASE()
                 ORDER BY DATA_LENGTH DESC, TABLE_NAME ASC'
            );
        } catch (\Throwable $e) {
            Logger::error('resource', "实时表大小回退失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            return [];
        }
        return array_map(fn ($r) => [
            'tableName' => (string) $r->tableName,
            'tableRows' => (string) (int) ($r->tableRows ?? 0),
            'dataSizeMb' => number_format(((float) ($r->dataLength ?? 0)) / (1024 * 1024), 2, '.', ''),
            'indexSizeMb' => number_format(((float) ($r->indexLength ?? 0)) / (1024 * 1024), 2, '.', ''),
        ], $tables);
    }

    // GET /monitor/resource/table-sizes/trend：指定表近 days 天快照，按时间升序
    public static function getTableSizeTrend(string $tableName, int $days): array
    {
        if ($days < 1) {
            $days = 7;
        }
        $cutoff = gmdate('Y-m-d H:i:s', time() - $days * 86400);
        try {
            $rows = Db::select(
                'SELECT snapshot_at AS snapshotAt, table_name AS tableName, table_rows AS tableRows,
                        data_size_mb AS dataSizeMb, index_size_mb AS indexSizeMb
                 FROM sys_table_size_snapshot
                 WHERE table_name = ? AND snapshot_at > ?
                 ORDER BY snapshot_at ASC',
                [$tableName, $cutoff]
            );
        } catch (\Throwable $e) {
            Logger::error('resource', "查询表大小趋势失败 table={$tableName}: {$e->getMessage()}\n" . $e->getTraceAsString());
            return [];
        }
        return array_map(fn ($r) => [
            'snapshotAt' => self::toIso($r->snapshotAt),
            'tableName' => (string) $r->tableName,
            'tableRows' => (string) $r->tableRows,
            'dataSizeMb' => (string) $r->dataSizeMb,
            'indexSizeMb' => (string) $r->indexSizeMb,
        ], $rows);
    }

    // 采集一批表大小快照：SHOW TABLE STATUS -> 批量 insert sys_table_size_snapshot + 删 30 天前
    // 对齐 NestJS _collectTableSizes（每 6 小时 cron 抢锁执行）
    public static function collectTableSizes(): void
    {
        $rows = Db::select('SHOW TABLE STATUS');
        $now = gmdate('Y-m-d H:i:s');   // UTC，对齐项目存储恒 UTC
        $records = [];
        foreach ($rows as $row) {
            $records[] = [
                'snapshot_at' => $now,
                'table_name' => (string) $row->Name,
                'table_rows' => (int) ($row->Rows ?? 0),
                'data_size_mb' => number_format(((float) ($row->Data_length ?? 0)) / (1024 * 1024), 2, '.', ''),
                'index_size_mb' => number_format(((float) ($row->Index_length ?? 0)) / (1024 * 1024), 2, '.', ''),
            ];
        }
        if ($records) {
            // 批量 insert（单表通常 < 100 行，无需分片）
            Db::table('sys_table_size_snapshot')->insert($records);
        }
        // 清理 30 天前快照
        $cutoff = gmdate('Y-m-d H:i:s', time() - 30 * 86400);
        Db::table('sys_table_size_snapshot')->where('snapshot_at', '<', $cutoff)->delete();
        Logger::info('resource', "采集 " . count($records) . " 张表大小");
    }

    // ========== Redis 内存快照 ==========

    // GET /monitor/resource/redis-memory：最新快照（List 头），无则 null
    public static function getLatestRedisMemory(): ?array
    {
        try {
            $raw = Redis::lindex(RedisKeys::SYS_MEM_SNAPSHOT, 0);
        } catch (\Throwable $e) {
            Logger::error('resource', "读取 redis 内存快照失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            return null;
        }
        if ($raw === null || $raw === false || $raw === '') {
            return null;
        }
        $snapshot = json_decode($raw, true);
        return is_array($snapshot) ? $snapshot : null;
    }

    // GET /monitor/resource/redis-memory/history：最近 limit 条概要（topKeys/prefixStats 置 null）
    public static function getRedisMemoryHistory(int $limit): array
    {
        if ($limit < 1) {
            $limit = 24;
        }
        try {
            $items = Redis::lrange(RedisKeys::SYS_MEM_SNAPSHOT, 0, $limit - 1) ?: [];
        } catch (\Throwable $e) {
            Logger::error('resource', "读取 redis 内存历史失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            return [];
        }
        $result = [];
        foreach ($items as $item) {
            $snapshot = json_decode($item, true);
            if (!is_array($snapshot)) {
                continue;
            }
            $snapshot['topKeys'] = null;
            $snapshot['prefixStats'] = null;
            $result[] = $snapshot;
        }
        return $result;
    }

    // 冷启动：List 为空时采集一条（不抢锁，对齐 Go WarmRedisMemorySnapshot）
    public static function warmRedisMemorySnapshot(): void
    {
        if (self::getLatestRedisMemory() === null) {
            try {
                self::sampleRedisMemorySnapshot();
            } catch (\Throwable $e) {
                Logger::error('resource', "冷启动采集 redis 内存快照失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            }
        }
    }

    // 采集一条 redis 内存快照并 LPUSH + LTRIM（对齐 Go sampleRedisMemorySnapshot）
    // 采样最多 SAMPLE_SIZE 个键，逐键取 MEMORY USAGE / TYPE / TTL，取 top-30 大键 + top-30 前缀统计
    public static function sampleRedisMemorySnapshot(): array
    {
        $info = self::redisMemoryInfo();
        $usedMemory = (int) ($info['used_memory'] ?? 0);
        $usedMemoryHuman = $info['used_memory_human'] ?? '';
        if ($usedMemoryHuman === '') {
            $usedMemoryHuman = '0B';
        }
        $totalKeys = (int) Redis::dbsize();

        $keySizes = [];        // [{key,bytes,type,ttl}]
        $prefixTotals = [];    // prefix -> {prefix,count,totalBytes}
        $cursor = '0';
        while (count($keySizes) < self::SAMPLE_SIZE) {
            [$cursor, $keys] = Redis::scan($cursor, ['MATCH' => '*', 'COUNT' => 100]);
            $keys = $keys ?: [];
            if (!$keys && (string) $cursor === '0') {
                break;
            }
            $remaining = self::SAMPLE_SIZE - count($keySizes);
            if (count($keys) > $remaining) {
                $keys = array_slice($keys, 0, $remaining);
            }
            foreach ($keys as $key) {
                $bytes = self::memoryUsage($key);
                $type = (string) Redis::type($key);
                $ttl = (int) Redis::ttl($key);   // -1 永不过期 / -2 不存在（对齐 Go 负值原样）
                $keySizes[] = ['key' => $key, 'bytes' => $bytes, 'type' => $type, 'ttl' => $ttl];

                // 前缀 = 前 1-2 个冒号分段
                $parts = explode(':', $key);
                $prefix = $parts[0];
                if (count($parts) >= 2) {
                    $prefix = $parts[0] . ':' . $parts[1];
                }
                if (!isset($prefixTotals[$prefix])) {
                    $prefixTotals[$prefix] = ['prefix' => $prefix, 'count' => 0, 'totalBytes' => 0];
                }
                $prefixTotals[$prefix]['count']++;
                $prefixTotals[$prefix]['totalBytes'] += $bytes;
            }
            if ((string) $cursor === '0') {
                break;
            }
        }

        // topKeys：按 bytes 降序取前 TOP_N
        usort($keySizes, fn ($a, $b) => $b['bytes'] <=> $a['bytes']);
        if (count($keySizes) > self::TOP_N) {
            $keySizes = array_slice($keySizes, 0, self::TOP_N);
        }

        // prefixStats：按 totalBytes 降序取前 PREFIX_TOP_N
        $prefixStats = array_values($prefixTotals);
        usort($prefixStats, fn ($a, $b) => $b['totalBytes'] <=> $a['totalBytes']);
        if (count($prefixStats) > self::PREFIX_TOP_N) {
            $prefixStats = array_slice($prefixStats, 0, self::PREFIX_TOP_N);
        }

        $snapshot = [
            'snapshotAt' => gmdate('Y-m-d\TH:i:s') . 'Z',   // RFC3339 UTC（对齐 Go time.RFC3339）
            'totalKeys' => $totalKeys,
            'usedMemory' => $usedMemory,
            'usedMemoryHuman' => $usedMemoryHuman,
            'sampledKeys' => count($keySizes),
            'topKeys' => $keySizes,
            'prefixStats' => $prefixStats,
        ];

        $raw = json_encode($snapshot, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
        Redis::lpush(RedisKeys::SYS_MEM_SNAPSHOT, $raw);
        Redis::ltrim(RedisKeys::SYS_MEM_SNAPSHOT, 0, RedisKeys::MEM_SNAPSHOT_MAX - 1);
        return $snapshot;
    }

    // 单键内存占用（字节）。predis 走 executeRaw MEMORY USAGE；失败回退 0
    private static function memoryUsage(string $key): int
    {
        try {
            $res = Redis::executeRaw(['MEMORY', 'USAGE', $key]);
            return (int) $res;
        } catch (\Throwable $e) {
            Logger::error('resource', "MEMORY USAGE 失败 key={$key}: {$e->getMessage()}\n" . $e->getTraceAsString());
            return 0;
        }
    }

    // INFO memory 段摊平为 key:value（与 CacheService::redisInfoFlat 同口径）
    private static function redisMemoryInfo(): array
    {
        $raw = Redis::info('memory');
        if (!is_array($raw)) {
            return [];
        }
        $flat = [];
        foreach ($raw as $key => $value) {
            if (is_array($value)) {
                foreach ($value as $subKey => $subValue) {
                    if (!is_array($subValue)) {
                        $flat[$subKey] = $subValue;
                    }
                }
            } else {
                $flat[$key] = $value;
            }
        }
        return $flat;
    }

    // DB DATETIME(UTC) -> RFC3339 字符串（对齐 Go *time.Time 序列化）；null 透传
    private static function toIso($dt): ?string
    {
        if ($dt === null || $dt === '') {
            return null;
        }
        $t = strtotime((string) $dt . ' UTC');
        if ($t === false) {
            return (string) $dt;
        }
        return gmdate('Y-m-d\TH:i:s', $t) . 'Z';
    }
}
