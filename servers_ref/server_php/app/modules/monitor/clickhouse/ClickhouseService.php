<?php

namespace app\modules\monitor\clickhouse;

use app\common\ApiException;
use app\common\ClickHouse;
use app\common\Env;
use app\common\Logger;

// ClickHouse 管理服务（逐行对齐 NestJS mon_clickhouse.service.ts）
// 全部走 CH HTTP 客户端；CH 不可用时客户端抛 ClickHouseUnavailableException（filter 映射 503）
// 表名/列名唯一注入面：先 system.tables/columns 存在性校验，再反引号拼接；值一律 {name:Type} 绑参
class ClickhouseService
{
    private const LIMIT = 500;

    // ========== 验证 ==========

    private static function validateTableName(string $tableName): string
    {
        $rows = ClickHouse::query(
            'SELECT name FROM system.tables WHERE database = currentDatabase() AND name = {name:String}',
            ['name' => $tableName]
        );
        if (!$rows) {
            throw new ApiException('表不存在');
        }
        return (string) $rows[0]['name'];
    }

    private static function validateColumnName(string $tableName, string $columnName): string
    {
        $rows = ClickHouse::query(
            'SELECT name FROM system.columns WHERE database = currentDatabase() AND table = {t:String} AND name = {n:String}',
            ['t' => $tableName, 'n' => $columnName]
        );
        if (!$rows) {
            throw new ApiException('列不存在');
        }
        return (string) $rows[0]['name'];
    }

    // ========== 表概览 ==========

    public static function getTables(): array
    {
        $tables = ClickHouse::query('
            SELECT
                name AS tableName,
                engine,
                total_rows AS totalRows,
                total_bytes AS totalBytes,
                partition_key AS partitionKey,
                sorting_key AS sortingKey,
                primary_key AS primaryKey,
                metadata_modification_time AS metadataModificationTime
            FROM system.tables
            WHERE database = currentDatabase()
              AND engine NOT IN (\'MaterializedView\', \'View\')
            ORDER BY name
        ');
        $parts = ClickHouse::query('
            SELECT
                table AS tableName,
                count() AS partitionCount,
                sum(rows) AS activeRows,
                sum(bytes_on_disk) AS diskBytes,
                min(min_date) AS minDate,
                max(max_date) AS maxDate
            FROM system.parts
            WHERE database = currentDatabase() AND active = 1
            GROUP BY table
            ORDER BY table
        ');

        $partsMap = [];
        foreach ($parts as $p) {
            $partsMap[(string) $p['tableName']] = $p;
        }

        return array_map(function ($t) use ($partsMap) {
            $name = (string) $t['tableName'];
            $p = $partsMap[$name] ?? null;
            return [
                'tableName' => $name,
                'engine' => (string) $t['engine'],
                'totalRows' => (int) $t['totalRows'],
                'totalBytes' => (int) $t['totalBytes'],
                'partitionKey' => (string) $t['partitionKey'],
                'sortingKey' => (string) $t['sortingKey'],
                'primaryKey' => (string) $t['primaryKey'],
                'metadataModificationTime' => (string) $t['metadataModificationTime'],
                'partitionCount' => $p ? (int) $p['partitionCount'] : 0,
                'activeRows' => $p ? (int) $p['activeRows'] : 0,
                'diskBytes' => $p ? (int) $p['diskBytes'] : 0,
                'minDate' => $p ? (string) $p['minDate'] : '',
                'maxDate' => $p ? (string) $p['maxDate'] : '',
            ];
        }, $tables);
    }

    // ========== Dashboard 概览 ==========

    // CH 不可用时返回 connected:false 降级槽位（dashboard 聚合用，不抛 503，对齐 NestJS getOverview try/catch）
    public static function getOverview(): array
    {
        try {
            $meta = ClickHouse::query('SELECT version() AS version, toString(uptime()) AS uptime, currentDatabase() AS db');
            $parts = ClickHouse::query('
                SELECT table AS tableName, sum(rows) AS rows, sum(bytes_on_disk) AS bytes
                FROM system.parts
                WHERE database = currentDatabase() AND active = 1
                GROUP BY table
                ORDER BY bytes DESC
            ');
            $totalRows = array_sum(array_map(fn ($p) => (int) $p['rows'], $parts));
            $totalBytes = array_sum(array_map(fn ($p) => (int) $p['bytes'], $parts));
            $uptimeSeconds = (int) ($meta[0]['uptime'] ?? 0);
            $days = intdiv($uptimeSeconds, 86400);
            $hours = intdiv($uptimeSeconds % 86400, 3600);
            $minutes = intdiv($uptimeSeconds % 3600, 60);
            return [
                'connected' => true,
                'version' => (string) ($meta[0]['version'] ?? ''),
                'database' => (string) ($meta[0]['db'] ?? ''),
                'uptime' => "{$days}天{$hours}小时{$minutes}分钟",
                'tableCount' => count($parts),
                'totalRows' => $totalRows,
                'totalBytes' => $totalBytes,
                'topTables' => array_map(fn ($p) => ['tableName' => (string) $p['tableName'], 'rows' => (int) $p['rows'], 'bytes' => (int) $p['bytes']], array_slice($parts, 0, 5)),
            ];
        } catch (\Throwable $e) {
            Logger::error('clickhouse', "getOverview 降级: {$e->getMessage()}\n" . $e->getTraceAsString());
            return ['connected' => false, 'version' => '', 'database' => '', 'uptime' => '', 'tableCount' => 0, 'totalRows' => 0, 'totalBytes' => 0, 'topTables' => []];
        }
    }

    // ========== 列信息 ==========

    public static function getColumns(string $tableName): array
    {
        $safe = self::validateTableName($tableName);
        return ClickHouse::query('
            SELECT
                name AS columnName,
                type AS columnType,
                default_kind AS defaultKind,
                default_expression AS defaultExpression,
                comment,
                is_in_sorting_key AS isInSortingKey,
                is_in_primary_key AS isInPrimaryKey,
                is_in_partition_key AS isInPartitionKey
            FROM system.columns
            WHERE database = currentDatabase() AND table = {t:String}
            ORDER BY position
        ', ['t' => $safe]);
    }

    // ========== 数据浏览 ==========

    public static function getTableData(string $tableName, array $q): array
    {
        $safe = self::validateTableName($tableName);

        $tableInfo = ClickHouse::query(
            'SELECT sorting_key AS sortingKey FROM system.tables WHERE database = currentDatabase() AND name = {t:String}',
            ['t' => $safe]
        );
        $sortingKey = (string) ($tableInfo[0]['sortingKey'] ?? '');

        $filterColumn = (string) ($q['filterColumn'] ?? '');
        $filterValue = (string) ($q['filterValue'] ?? '');
        $filterMode = (string) ($q['filterMode'] ?? '');
        $orderByColumn = (string) ($q['orderByColumn'] ?? '');
        $isAsc = (string) ($q['isAsc'] ?? '');

        $whereClause = '';
        $params = [];
        if ($filterColumn !== '' && $filterValue !== '') {
            $safeCol = self::validateColumnName($safe, $filterColumn);
            if ($filterMode === 'exact') {
                $whereClause = "WHERE `$safeCol` = {filterVal:String}";
                $params['filterVal'] = $filterValue;
            } else {
                $whereClause = "WHERE toString(`$safeCol`) LIKE {filterVal:String}";
                $params['filterVal'] = '%' . $filterValue . '%';
            }
        }

        $orderClause = '';
        if ($orderByColumn !== '') {
            $safeOrderCol = self::validateColumnName($safe, $orderByColumn);
            $direction = $isAsc === 'ascending' ? 'ASC' : 'DESC';
            $orderClause = "ORDER BY `$safeOrderCol` $direction";
        } elseif ($sortingKey !== '') {
            $orderClause = "ORDER BY $sortingKey";
        }

        $pageNum = max(1, (int) ($q['pageNum'] ?? 1));
        $pageSize = (int) ($q['pageSize'] ?? self::LIMIT);
        if ($pageSize < 1) {
            $pageSize = self::LIMIT;
        }
        $take = $pageSize;
        $skip = ($pageNum - 1) * $pageSize;

        $countRows = ClickHouse::query("SELECT count() AS total FROM `$safe` $whereClause", $params);
        $rows = ClickHouse::query(
            "SELECT * FROM `$safe` $whereClause $orderClause LIMIT {lim:UInt32} OFFSET {off:UInt32}",
            $params + ['lim' => $take, 'off' => $skip]
        );

        $total = (int) ($countRows[0]['total'] ?? 0);

        if ($rows) {
            $columns = array_keys($rows[0]);
        } else {
            $colResult = ClickHouse::query(
                'SELECT name AS columnName FROM system.columns WHERE database = currentDatabase() AND table = {t:String} ORDER BY position',
                ['t' => $safe]
            );
            $columns = array_map(fn ($c) => (string) $c['columnName'], $colResult);
        }

        return ['rows' => $rows, 'total' => $total, 'columns' => $columns];
    }

    // ========== 建表语句 ==========

    public static function getCreateSql(string $tableName): array
    {
        $safe = self::validateTableName($tableName);
        $rows = ClickHouse::query("SHOW CREATE TABLE `$safe`");
        return ['tableName' => $safe, 'createSql' => (string) ($rows[0]['statement'] ?? '')];
    }

    // ========== DDL 文件 ==========

    private static function readDdlFile(): string
    {
        $ddlPath = rtrim(Env::clickhouseDdlDir(), '/') . '/clickhouse_ddl.sql';
        $raw = @file_get_contents($ddlPath);
        if ($raw === false) {
            Logger::warning('clickhouse', "DDL 文件不存在: $ddlPath");
            throw new ApiException('clickhouse_ddl.sql 文件不存在');
        }
        // DDL 用 __DB__ 占位模板，按当前库名替换
        return str_replace('__DB__', Env::clickhouseDatabase(), $raw);
    }

    public static function getDdlContent(): array
    {
        return ['content' => self::readDdlFile(), 'database' => Env::clickhouseDatabase()];
    }

    // ========== 执行 DDL ==========

    public static function executeDdl(): array
    {
        $content = self::readDdlFile();
        $currentDb = Env::clickhouseDatabase();
        $statements = ClickhouseSqlParser::splitSqlStatements($content);

        $results = ['total' => count($statements), 'executed' => 0, 'skipped' => 0, 'warnings' => [], 'errors' => []];
        $skippedCloneTables = [];

        foreach ($statements as $stmt) {
            $targetDb = ClickhouseSqlParser::extractTargetDatabase($stmt);

            if (preg_match('/^\s*CREATE\s+DATABASE\b/i', $stmt)) {
                $results['skipped']++;
                continue;
            }
            if ($targetDb !== null && $targetDb !== $currentDb) {
                $results['skipped']++;
                continue;
            }
            if ($targetDb === null) {
                $results['skipped']++;
                continue;
            }

            if (preg_match('/ALTER\s+TABLE\s+(\w+\.\w+)/i', $stmt, $am) && in_array($am[1], $skippedCloneTables, true)) {
                $results['skipped']++;
                continue;
            }

            // CREATE TABLE x.y AS a.b 克隆：用源表完整建表语句改写目标库名
            if (preg_match('/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+\.\w+)\s+AS\s+(\w+)\.(\w+)/i', $stmt, $cloneMatch)) {
                $fullTarget = $cloneMatch[1];
                $sourceKey = $cloneMatch[2] . '.' . $cloneMatch[3];
                $sourceStmt = null;
                foreach ($statements as $s) {
                    if (preg_match('/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+\.\w+)\s*\(/i', $s, $m) && $m[1] === $sourceKey) {
                        $sourceStmt = $s;
                        break;
                    }
                }
                if ($sourceStmt !== null) {
                    $rewritten = preg_replace('/\b' . preg_quote($sourceKey, '/') . '\b/', $fullTarget, $sourceStmt, 1);
                    try {
                        ClickHouse::command($rewritten);
                        $results['executed']++;
                    } catch (\Throwable $e) {
                        Logger::error('clickhouse', "DDL 克隆失败: {$e->getMessage()}\n" . $e->getTraceAsString());
                        $results['errors'][] = ['sql' => strlen($rewritten) > 200 ? substr($rewritten, 0, 200) . '...' : $rewritten, 'error' => $e->getMessage()];
                        $skippedCloneTables[] = $fullTarget;
                    }
                    continue;
                }
                $results['skipped']++;
                $skippedCloneTables[] = $fullTarget;
                $results['warnings'][] = "跳过: DDL 中无 $sourceKey 的完整建表定义";
                continue;
            }

            try {
                ClickHouse::command($stmt);
                $results['executed']++;
            } catch (\Throwable $e) {
                Logger::error('clickhouse', "DDL 执行失败: {$e->getMessage()}\n" . $e->getTraceAsString());
                $results['errors'][] = ['sql' => strlen($stmt) > 200 ? substr($stmt, 0, 200) . '...' : $stmt, 'error' => $e->getMessage()];
            }
        }

        // 自动补列
        $diff = self::getSchemaDiff();
        foreach ($diff['diffs'] as $tableDiff) {
            if ($tableDiff['status'] === 'missing') {
                continue;
            }
            foreach ($tableDiff['missingColumns'] as $col) {
                $defaultClause = $col['defaultKind'] !== '' ? " {$col['defaultKind']} {$col['defaultExpression']}" : '';
                $alterSql = "ALTER TABLE `$currentDb`.`{$tableDiff['tableName']}` ADD COLUMN IF NOT EXISTS `{$col['name']}` {$col['type']}$defaultClause";
                $results['total']++;
                try {
                    ClickHouse::command($alterSql);
                    $results['executed']++;
                } catch (\Throwable $e) {
                    Logger::error('clickhouse', "补列失败: {$e->getMessage()}\n" . $e->getTraceAsString());
                    $results['errors'][] = ['sql' => $alterSql, 'error' => $e->getMessage()];
                }
            }
            foreach ($tableDiff['typeChanges'] as $tc) {
                $results['warnings'][] = "{$tableDiff['tableName']}.{$tc['name']} 类型不一致(期望 {$tc['expected']}, 实际 {$tc['actual']}), 需手动 MODIFY COLUMN";
            }
            foreach ($tableDiff['defaultChanges'] as $dc) {
                $results['warnings'][] = "{$tableDiff['tableName']}.{$dc['name']} 默认值不一致(期望 {$dc['expected']}, 实际 {$dc['actual']}), 需手动 MODIFY COLUMN";
            }
            if ($tableDiff['engineDiff']) {
                $results['warnings'][] = "{$tableDiff['tableName']} 引擎不一致(期望 {$tableDiff['engineDiff']['expected']}, 实际 {$tableDiff['engineDiff']['actual']}), 需手动重建表";
            }
            if ($tableDiff['sortingKeyDiff']) {
                $results['warnings'][] = "{$tableDiff['tableName']} 排序键不一致(期望 {$tableDiff['sortingKeyDiff']['expected']}, 实际 {$tableDiff['sortingKeyDiff']['actual']}), 需手动重建表";
            }
            if ($tableDiff['partitionKeyDiff']) {
                $results['warnings'][] = "{$tableDiff['tableName']} 分区键不一致(期望 {$tableDiff['partitionKeyDiff']['expected']}, 实际 {$tableDiff['partitionKeyDiff']['actual']}), 需手动重建表";
            }
            if ($tableDiff['ttlDiff']) {
                $results['warnings'][] = "{$tableDiff['tableName']} TTL 不一致(期望 {$tableDiff['ttlDiff']['expected']}, 实际 {$tableDiff['ttlDiff']['actual']}), 需手动 MODIFY TTL";
            }
            if ($tableDiff['extraColumns']) {
                $results['warnings'][] = "{$tableDiff['tableName']} 实际多出列 " . implode(', ', $tableDiff['extraColumns']) . "(DDL 未定义, 不自动删除)";
            }
        }

        foreach ($diff['mvDiffs'] as $mv) {
            if ($mv['status'] === 'missing') {
                $results['warnings'][] = "物化视图 {$mv['name']} 缺失(DDL 有定义但库中没有), 需手动创建";
            } elseif ($mv['status'] === 'drift') {
                if ($mv['toTableDiff']) {
                    $results['warnings'][] = "物化视图 {$mv['name']} 目标表不一致(期望 {$mv['toTableDiff']['expected']}, 实际 {$mv['toTableDiff']['actual']}), 需手动重建";
                }
                if ($mv['selectDiff']) {
                    $results['warnings'][] = "物化视图 {$mv['name']} SELECT 不一致, 需手动重建";
                }
            }
        }
        if ($diff['unexpectedTables']) {
            $results['warnings'][] = 'DDL 外的额外表: ' . implode(', ', $diff['unexpectedTables']) . '(不自动删除)';
        }
        if ($diff['unexpectedMvs']) {
            $results['warnings'][] = 'DDL 外的额外物化视图: ' . implode(', ', $diff['unexpectedMvs']) . '(不自动删除)';
        }

        Logger::info('clickhouse', "DDL 执行完成: executed={$results['executed']}, skipped={$results['skipped']}, warnings=" . count($results['warnings']) . ', errors=' . count($results['errors']));
        return $results;
    }

    // ========== Schema 快照 ==========

    public static function getSchemaSnapshot(): array
    {
        $tables = ClickHouse::query('
            SELECT
                name AS tableName, engine, engine_full AS engineFull,
                partition_key AS partitionKey, sorting_key AS sortingKey,
                primary_key AS primaryKey, sampling_key AS samplingKey,
                create_table_query AS createTableQuery
            FROM system.tables
            WHERE database = currentDatabase() AND engine NOT IN (\'MaterializedView\', \'View\')
            ORDER BY name
        ');
        $allColumns = ClickHouse::query('
            SELECT table AS tableName, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
            FROM system.columns WHERE database = currentDatabase()
            ORDER BY table, position
        ');

        $columnsByTable = [];
        foreach ($allColumns as $col) {
            $columnsByTable[(string) $col['tableName']][] = [
                'name' => (string) $col['name'], 'type' => (string) $col['type'],
                'defaultKind' => (string) $col['defaultKind'], 'defaultExpression' => (string) $col['defaultExpression'],
            ];
        }

        return [
            'database' => Env::clickhouseDatabase(),
            'tables' => array_map(function ($t) use ($columnsByTable) {
                $name = (string) $t['tableName'];
                $ttlExpression = '';
                if (preg_match('/TTL\s+(.+?)(?:\s+SETTINGS|\s*$)/is', (string) $t['createTableQuery'], $m)) {
                    $ttlExpression = trim($m[1]);
                }
                return [
                    'tableName' => $name,
                    'engine' => (string) $t['engine'], 'engineFull' => (string) $t['engineFull'],
                    'partitionKey' => (string) $t['partitionKey'], 'sortingKey' => (string) $t['sortingKey'],
                    'primaryKey' => (string) $t['primaryKey'], 'samplingKey' => (string) $t['samplingKey'],
                    'ttlExpression' => $ttlExpression,
                    'columns' => $columnsByTable[$name] ?? [],
                    'createTableSql' => (string) $t['createTableQuery'],
                ];
            }, $tables),
        ];
    }

    // ========== Schema Diff ==========

    public static function getSchemaDiff(): array
    {
        $content = self::readDdlFile();
        $currentDb = Env::clickhouseDatabase();

        $expectedTables = ClickhouseSqlParser::parseDdlForDatabase($content, $currentDb);
        $expectedMvs = ClickhouseSqlParser::parseDdlMaterializedViews($content, $currentDb);

        $actualTables = ClickHouse::query('
            SELECT name, engine, engine_full AS engineFull, partition_key AS partitionKey,
                   sorting_key AS sortingKey, create_table_query AS createTableQuery
            FROM system.tables WHERE database = currentDatabase() AND engine NOT IN (\'MaterializedView\', \'View\')
        ');
        $actualColumns = ClickHouse::query('
            SELECT table, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
            FROM system.columns WHERE database = currentDatabase() ORDER BY table, position
        ');
        $actualMvs = ClickHouse::query('
            SELECT name, create_table_query AS createTableQuery
            FROM system.tables WHERE database = currentDatabase() AND engine = \'MaterializedView\'
        ');

        $actualTableMap = [];
        foreach ($actualTables as $t) {
            $actualTableMap[(string) $t['name']] = $t;
        }
        $actualColMap = [];
        foreach ($actualColumns as $col) {
            $actualColMap[(string) $col['table']][] = [
                'name' => (string) $col['name'], 'type' => (string) $col['type'],
                'defaultKind' => (string) $col['defaultKind'], 'defaultExpression' => (string) $col['defaultExpression'],
            ];
        }

        $diffs = [];
        foreach ($expectedTables as $tableName => $expected) {
            $actualTable = $actualTableMap[$tableName] ?? null;
            if ($actualTable === null) {
                $diffs[] = [
                    'tableName' => $tableName, 'status' => 'missing',
                    'missingColumns' => $expected['columns'], 'typeChanges' => [], 'defaultChanges' => [], 'extraColumns' => [],
                    'engineDiff' => null, 'sortingKeyDiff' => null, 'partitionKeyDiff' => null, 'ttlDiff' => null,
                ];
                continue;
            }

            $actualCols = $actualColMap[$tableName] ?? [];
            $actualColByName = [];
            foreach ($actualCols as $c) {
                $actualColByName[$c['name']] = $c;
            }

            $missingColumns = [];
            $typeChanges = [];
            $defaultChanges = [];

            foreach ($expected['columns'] as $expCol) {
                $actual = $actualColByName[$expCol['name']] ?? null;
                if ($actual === null) {
                    $missingColumns[] = $expCol;
                } else {
                    if (ClickhouseSqlParser::normalizeType($expCol['type']) !== ClickhouseSqlParser::normalizeType($actual['type'])) {
                        $typeChanges[] = ['name' => $expCol['name'], 'expected' => $expCol['type'], 'actual' => $actual['type']];
                    }
                    $expDef = trim(implode(' ', array_filter([$expCol['defaultKind'], $expCol['defaultExpression']])));
                    $actDef = trim(implode(' ', array_filter([$actual['defaultKind'], $actual['defaultExpression']])));
                    if (ClickhouseSqlParser::normalizeDefault($expDef) !== ClickhouseSqlParser::normalizeDefault($actDef)) {
                        $defaultChanges[] = ['name' => $expCol['name'], 'expected' => $expDef !== '' ? $expDef : '(none)', 'actual' => $actDef !== '' ? $actDef : '(none)'];
                    }
                }
            }

            $expectedColNames = array_map(fn ($c) => $c['name'], $expected['columns']);
            $extraColumns = array_values(array_filter(array_map(fn ($c) => $c['name'], $actualCols), fn ($n) => !in_array($n, $expectedColNames, true)));

            $actualEnginePart = ClickhouseSqlParser::extractEnginePart((string) $actualTable['engineFull']);
            $engineDiff = ClickhouseSqlParser::normalizeEngine($expected['engineFull']) !== ClickhouseSqlParser::normalizeEngine($actualEnginePart)
                ? ['expected' => $expected['engineFull'], 'actual' => $actualEnginePart] : null;
            $sortingKeyDiff = $expected['sortingKey'] !== '' && ClickhouseSqlParser::normalizeKey($expected['sortingKey']) !== ClickhouseSqlParser::normalizeKey((string) $actualTable['sortingKey'])
                ? ['expected' => $expected['sortingKey'], 'actual' => (string) $actualTable['sortingKey']] : null;
            $partitionKeyDiff = $expected['partitionKey'] !== '' && ClickhouseSqlParser::normalizeKey($expected['partitionKey']) !== ClickhouseSqlParser::normalizeKey((string) $actualTable['partitionKey'])
                ? ['expected' => $expected['partitionKey'], 'actual' => (string) $actualTable['partitionKey']] : null;

            $actualTtl = ClickhouseSqlParser::extractTtlFromCreateQuery((string) $actualTable['createTableQuery']);
            $ttlDiff = ($expected['ttl'] !== '' || $actualTtl !== '') && ClickhouseSqlParser::normalizeTtl($expected['ttl']) !== ClickhouseSqlParser::normalizeTtl($actualTtl)
                ? ['expected' => $expected['ttl'] !== '' ? $expected['ttl'] : '(none)', 'actual' => $actualTtl !== '' ? $actualTtl : '(none)'] : null;

            $hasDrift = $missingColumns || $typeChanges || $defaultChanges || $extraColumns || $engineDiff || $sortingKeyDiff || $partitionKeyDiff || $ttlDiff;
            $diffs[] = [
                'tableName' => $tableName, 'status' => $hasDrift ? 'drift' : 'ok',
                'missingColumns' => $missingColumns, 'typeChanges' => $typeChanges, 'defaultChanges' => $defaultChanges, 'extraColumns' => $extraColumns,
                'engineDiff' => $engineDiff, 'sortingKeyDiff' => $sortingKeyDiff, 'partitionKeyDiff' => $partitionKeyDiff, 'ttlDiff' => $ttlDiff,
            ];
        }

        $expectedNames = array_keys($expectedTables);
        $unexpectedTables = array_values(array_filter(array_map(fn ($t) => (string) $t['name'], $actualTables), fn ($n) => !in_array($n, $expectedNames, true)));

        $actualMvMap = [];
        foreach ($actualMvs as $mv) {
            $actualMvMap[(string) $mv['name']] = $mv;
        }
        $mvDiffs = [];
        foreach ($expectedMvs as $expected) {
            $actual = $actualMvMap[$expected['name']] ?? null;
            if ($actual === null) {
                $mvDiffs[] = ['name' => $expected['name'], 'status' => 'missing', 'toTableDiff' => null, 'selectDiff' => null];
                continue;
            }
            $actualTo = ClickhouseSqlParser::extractMvToTable((string) $actual['createTableQuery']);
            $toTableDiff = $expected['toTable'] !== '' && $actualTo !== '' && ClickhouseSqlParser::normalizeKey($expected['toTable']) !== ClickhouseSqlParser::normalizeKey($actualTo)
                ? ['expected' => $expected['toTable'], 'actual' => $actualTo] : null;
            $actualSelect = ClickhouseSqlParser::normalizeMvSelect(ClickhouseSqlParser::extractMvSelect((string) $actual['createTableQuery']));
            $expectedSelect = ClickhouseSqlParser::normalizeMvSelect($expected['selectBody']);
            $selectDiff = $expectedSelect !== '' && $actualSelect !== '' && $expectedSelect !== $actualSelect
                ? ['expected' => $expected['selectBody'], 'actual' => ClickhouseSqlParser::extractMvSelect((string) $actual['createTableQuery'])] : null;
            $hasDrift = $toTableDiff || $selectDiff;
            $mvDiffs[] = ['name' => $expected['name'], 'status' => $hasDrift ? 'drift' : 'ok', 'toTableDiff' => $toTableDiff, 'selectDiff' => $selectDiff];
        }

        $expectedMvNames = array_map(fn ($mv) => $mv['name'], $expectedMvs);
        $unexpectedMvs = array_values(array_filter(array_map(fn ($mv) => (string) $mv['name'], $actualMvs), fn ($n) => !in_array($n, $expectedMvNames, true)));

        return ['database' => $currentDb, 'diffs' => $diffs, 'unexpectedTables' => $unexpectedTables, 'mvDiffs' => $mvDiffs, 'unexpectedMvs' => $unexpectedMvs];
    }
}
