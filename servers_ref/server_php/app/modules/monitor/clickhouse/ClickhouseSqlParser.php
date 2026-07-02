<?php

namespace app\modules\monitor\clickhouse;

// ClickHouse DDL/SQL 解析工具（逐行对齐 NestJS mon_clickhouse.service.ts 底部的解析函数）
// 纯函数：输入 SQL 文本 → 输出结构，不碰 IO。仅供 ClickhouseService 的 execute-ddl / schema-diff 用
class ClickhouseSqlParser
{
    // 按分号切分语句，正确跳过单/双引号、反引号、行注释、块注释内的分号
    public static function splitSqlStatements(string $sql): array
    {
        $statements = [];
        $current = '';
        $inSingleQuote = false;
        $inDoubleQuote = false;
        $inBacktick = false;
        $inLineComment = false;
        $inBlockComment = false;
        $len = strlen($sql);

        for ($i = 0; $i < $len; $i++) {
            $ch = $sql[$i];
            $next = $i + 1 < $len ? $sql[$i + 1] : '';

            if ($inLineComment) {
                if ($ch === "\n") {
                    $inLineComment = false;
                }
                continue;
            }
            if ($inBlockComment) {
                if ($ch === '*' && $next === '/') {
                    $i++;
                    $inBlockComment = false;
                }
                continue;
            }
            if ($inSingleQuote) {
                $current .= $ch;
                if ($ch === '\\') {
                    $current .= $next;
                    $i++;
                } elseif ($ch === "'" && $next === "'") {
                    $current .= "'";
                    $i++;
                } elseif ($ch === "'") {
                    $inSingleQuote = false;
                }
                continue;
            }
            if ($inDoubleQuote) {
                $current .= $ch;
                if ($ch === '"') {
                    $inDoubleQuote = false;
                }
                continue;
            }
            if ($inBacktick) {
                $current .= $ch;
                if ($ch === '`') {
                    $inBacktick = false;
                }
                continue;
            }

            if ($ch === '-' && $next === '-') {
                $inLineComment = true;
                $i++;
                continue;
            }
            if ($ch === '/' && $next === '*') {
                $inBlockComment = true;
                $i++;
                continue;
            }
            if ($ch === "'") {
                $inSingleQuote = true;
                $current .= $ch;
                continue;
            }
            if ($ch === '"') {
                $inDoubleQuote = true;
                $current .= $ch;
                continue;
            }
            if ($ch === '`') {
                $inBacktick = true;
                $current .= $ch;
                continue;
            }

            if ($ch === ';') {
                $trimmed = trim($current);
                if ($trimmed !== '') {
                    $statements[] = $trimmed;
                }
                $current = '';
                continue;
            }

            $current .= $ch;
        }

        $trimmed = trim($current);
        if ($trimmed !== '') {
            $statements[] = $trimmed;
        }

        return $statements;
    }

    public static function extractTargetDatabase(string $sql): ?string
    {
        if (preg_match('/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\./i', $sql, $m)) {
            return $m[1];
        }
        if (preg_match('/ALTER\s+TABLE\s+(\w+)\./i', $sql, $m)) {
            return $m[1];
        }
        if (preg_match('/CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\./i', $sql, $m)) {
            return $m[1];
        }
        return null;
    }

    // 解析 DDL 中目标库的所有建表定义（含 clone AS 派生、ALTER ADD COLUMN 补列），返回 [tableName => def]
    public static function parseDdlForDatabase(string $content, string $targetDb): array
    {
        $statements = self::splitSqlStatements($content);

        $allDefs = [];
        $clones = [];

        foreach ($statements as $stmt) {
            if (preg_match('/^\s*CREATE\s+DATABASE\b/i', $stmt)) {
                continue;
            }
            if (preg_match('/^\s*CREATE\s+MATERIALIZED\s+VIEW\b/i', $stmt)) {
                continue;
            }

            if (preg_match('/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s+AS\s+(\w+)\.(\w+)/i', $stmt, $cloneMatch)) {
                $clones[$cloneMatch[1] . '.' . $cloneMatch[2]] = $cloneMatch[3] . '.' . $cloneMatch[4];
                continue;
            }

            if (preg_match('/CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s*\(/i', $stmt, $createMatch)) {
                $fullKey = $createMatch[1] . '.' . $createMatch[2];
                $allDefs[$fullKey] = [
                    'columns' => self::parseCreateTableColumns($stmt),
                    'engineFull' => self::extractEngineFullFromDdl($stmt),
                    'partitionKey' => self::extractClauseBetween($stmt, 'PARTITION BY', ['ORDER BY', 'PRIMARY KEY', 'TTL', 'SETTINGS']),
                    'sortingKey' => self::extractClauseBetween($stmt, 'ORDER BY', ['TTL', 'SETTINGS', 'SAMPLE BY']),
                    'ttl' => self::extractClauseBetween($stmt, 'TTL', ['SETTINGS']),
                ];
                continue;
            }

            if (preg_match('/ALTER\s+TABLE\s+(\w+)\.(\w+)\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?/i', $stmt, $alterMatch, PREG_OFFSET_CAPTURE)) {
                $fullKey = $alterMatch[1][0] . '.' . $alterMatch[2][0];
                $rest = substr($stmt, $alterMatch[0][1] + strlen($alterMatch[0][0]));
                $col = self::parseColumnDef($rest);
                if ($col !== null && isset($allDefs[$fullKey])) {
                    $exists = false;
                    foreach ($allDefs[$fullKey]['columns'] as $c) {
                        if ($c['name'] === $col['name']) {
                            $exists = true;
                            break;
                        }
                    }
                    if (!$exists) {
                        $allDefs[$fullKey]['columns'][] = $col;
                    }
                }
            }
        }

        $result = [];
        foreach ($allDefs as $fullKey => $def) {
            [$db, $table] = explode('.', $fullKey);
            if ($db === $targetDb) {
                $result[$table] = $def;
            }
        }

        foreach ($clones as $fullKey => $sourceKey) {
            [$db, $table] = explode('.', $fullKey);
            if ($db !== $targetDb) {
                continue;
            }
            if (isset($allDefs[$sourceKey])) {
                $source = $allDefs[$sourceKey];
                $result[$table] = [
                    'columns' => $source['columns'],
                    'engineFull' => $source['engineFull'],
                    'partitionKey' => $source['partitionKey'],
                    'sortingKey' => $source['sortingKey'],
                    'ttl' => $source['ttl'],
                ];
            }
        }

        foreach ($statements as $stmt) {
            if (!preg_match('/ALTER\s+TABLE\s+(\w+)\.(\w+)\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?/i', $stmt, $alterMatch, PREG_OFFSET_CAPTURE)) {
                continue;
            }
            $db = $alterMatch[1][0];
            $table = $alterMatch[2][0];
            if ($db !== $targetDb || !isset($result[$table])) {
                continue;
            }
            $rest = substr($stmt, $alterMatch[0][1] + strlen($alterMatch[0][0]));
            $col = self::parseColumnDef($rest);
            if ($col !== null) {
                $exists = false;
                foreach ($result[$table]['columns'] as $c) {
                    if ($c['name'] === $col['name']) {
                        $exists = true;
                        break;
                    }
                }
                if (!$exists) {
                    $result[$table]['columns'][] = $col;
                }
            }
        }

        return $result;
    }

    private static function stripLineComments(string $sql): string
    {
        $result = '';
        $inQuote = false;
        $i = 0;
        $len = strlen($sql);
        while ($i < $len) {
            $ch = $sql[$i];
            if ($inQuote) {
                $result .= $ch;
                if ($ch === "'" && ($i + 1 < $len ? $sql[$i + 1] : '') === "'") {
                    $result .= "'";
                    $i += 2;
                    continue;
                }
                if ($ch === "'") {
                    $inQuote = false;
                }
                $i++;
                continue;
            }
            if ($ch === "'") {
                $inQuote = true;
                $result .= $ch;
                $i++;
                continue;
            }
            if ($ch === '-' && ($i + 1 < $len ? $sql[$i + 1] : '') === '-') {
                $nl = strpos($sql, "\n", $i);
                $i = $nl === false ? $len : $nl;
                continue;
            }
            $result .= $ch;
            $i++;
        }
        return $result;
    }

    private static function parseCreateTableColumns(string $sql): array
    {
        $bodyStart = strpos($sql, '(');
        if ($bodyStart === false) {
            return [];
        }

        $depth = 1;
        $i = $bodyStart + 1;
        $len = strlen($sql);
        while ($i < $len && $depth > 0) {
            $ch = $sql[$i];
            if ($ch === "'") {
                $i++;
                while ($i < $len && $sql[$i] !== "'") {
                    $i++;
                }
                $i++;
                continue;
            }
            if ($ch === '(') {
                $depth++;
            }
            if ($ch === ')') {
                $depth--;
            }
            $i++;
        }
        $rawBody = substr($sql, $bodyStart + 1, $i - 1 - ($bodyStart + 1));
        $body = self::stripLineComments($rawBody);

        $parts = [];
        $current = '';
        $depth = 0;
        $blen = strlen($body);
        for ($j = 0; $j < $blen; $j++) {
            $ch = $body[$j];
            if ($ch === '(') {
                $depth++;
            }
            if ($ch === ')') {
                $depth--;
            }
            if ($ch === ',' && $depth === 0) {
                $parts[] = trim($current);
                $current = '';
            } else {
                $current .= $ch;
            }
        }
        if (trim($current) !== '') {
            $parts[] = trim($current);
        }

        $cols = [];
        foreach ($parts as $part) {
            $col = self::parseColumnDef($part);
            if ($col !== null) {
                $cols[] = $col;
            }
        }
        return $cols;
    }

    private static function parseColumnDef(string $line): ?array
    {
        $trimmed = trim($line);
        if ($trimmed === '') {
            return null;
        }

        if (!preg_match('/^`?(\w+)`?\s+/', $trimmed, $nameMatch)) {
            return null;
        }
        $name = $nameMatch[1];
        $pos = strlen($nameMatch[0]);

        $type = '';
        $depth = 0;
        $len = strlen($trimmed);
        while ($pos < $len) {
            $ch = $trimmed[$pos];
            if ($ch === '(') {
                $depth++;
            }
            if ($ch === ')') {
                $depth--;
            }
            if ($ch === ' ' && $depth === 0) {
                break;
            }
            $type .= $ch;
            $pos++;
        }

        if ($type === '') {
            return null;
        }

        $defaultKind = '';
        $defaultExpression = '';
        $rest = trim(substr($trimmed, $pos));
        if (preg_match('/^(DEFAULT|MATERIALIZED|ALIAS)\s+/i', $rest, $defMatch)) {
            $defaultKind = strtoupper($defMatch[1]);
            $expr = substr($rest, strlen($defMatch[0]));
            $expr = preg_replace('/\s+AFTER\s+\S+\s*$/i', '', $expr);
            $expr = preg_replace("/\s+COMMENT\s+'(?:[^'\\\\]|\\\\.)*'\s*$/i", '', $expr);
            $defaultExpression = trim($expr);
        }

        return ['name' => $name, 'type' => $type, 'defaultKind' => $defaultKind, 'defaultExpression' => $defaultExpression];
    }

    private static function extractEngineFullFromDdl(string $sql): string
    {
        if (preg_match('/\)\s*ENGINE\s*=\s*(\w+(?:\([^)]*\))?)/i', $sql, $m)) {
            return $m[1];
        }
        return '';
    }

    private static function extractClauseBetween(string $sql, string $startKeyword, array $stopKeywords): string
    {
        if (!preg_match('/\)\s*ENGINE\b/i', $sql, $m, PREG_OFFSET_CAPTURE)) {
            return '';
        }
        $afterEngine = substr($sql, $m[0][1]);

        if (!preg_match('/\b' . preg_quote($startKeyword, '/') . '\s+/i', $afterEngine, $startMatch, PREG_OFFSET_CAPTURE)) {
            return '';
        }

        $start = $startMatch[0][1] + strlen($startMatch[0][0]);
        $end = strlen($afterEngine);

        foreach ($stopKeywords as $stop) {
            if (preg_match('/\b' . preg_quote($stop, '/') . '\b/i', substr($afterEngine, $start), $stopMatch, PREG_OFFSET_CAPTURE)) {
                if ($start + $stopMatch[0][1] < $end) {
                    $end = $start + $stopMatch[0][1];
                }
            }
        }

        return trim(substr($afterEngine, $start, $end - $start));
    }

    public static function normalizeKey(string $key): string
    {
        $s = trim($key);
        if (str_starts_with($s, '(') && str_ends_with($s, ')')) {
            $s = substr($s, 1, -1);
        }
        return trim(preg_replace('/\s+/', ' ', $s));
    }

    private const DECIMAL_PRECISION = [32 => 9, 64 => 18, 128 => 38, 256 => 76];

    public static function normalizeType(string $type): string
    {
        if (preg_match('/^Decimal(\d+)\((\d+)\)$/', $type, $m)) {
            $precision = self::DECIMAL_PRECISION[(int) $m[1]] ?? null;
            if ($precision !== null) {
                return "Decimal($precision, {$m[2]})";
            }
        }
        if (preg_match('/^(Nullable|LowCardinality|Array)\((.+)\)$/', $type, $nm)) {
            return "{$nm[1]}(" . self::normalizeType($nm[2]) . ')';
        }
        return $type;
    }

    public static function normalizeDefault(string $def): string
    {
        return strtolower(trim(preg_replace('/\s+/', ' ', $def)));
    }

    public static function extractEnginePart(string $engineFull): string
    {
        if (preg_match('/^(\w+(?:\([^)]*\))?)/', $engineFull, $m)) {
            return $m[1];
        }
        return $engineFull;
    }

    public static function normalizeEngine(string $engine): string
    {
        return preg_replace('/\(\)$/', '', preg_replace('/\s+/', '', $engine));
    }

    public static function normalizeTtl(string $ttl): string
    {
        $s = strtolower(trim(preg_replace('/\s+/', ' ', $ttl)));
        $s = preg_replace_callback('/interval\s+(\d+)\s+(second|minute|hour|day|week|month|quarter|year)/', fn ($m) => "tointerval{$m[2]}({$m[1]})", $s);
        $s = preg_replace('/\s+delete\s*$/', '', $s);
        return $s;
    }

    public static function extractTtlFromCreateQuery(string $sql): string
    {
        if (preg_match('/\bTTL\s+(.+?)(?:\s+SETTINGS\b|\s*$)/i', $sql, $m)) {
            return trim($m[1]);
        }
        return '';
    }

    public static function extractMvToTable(string $sql): string
    {
        if (preg_match('/\bTO\s+(?:\w+\.)?(\w+)/i', $sql, $m)) {
            return $m[1];
        }
        return '';
    }

    public static function extractMvSelect(string $sql): string
    {
        if (preg_match('/\bAS\s+(SELECT\b.+)/is', $sql, $m)) {
            return $m[1];
        }
        return '';
    }

    public static function normalizeMvSelect(string $select): string
    {
        $s = str_replace('`', '', $select);
        $s = preg_replace('/\b\w+\./', '', $s);
        $s = preg_replace('/\s+/', ' ', $s);
        $s = preg_replace('/\s*,\s*/', ', ', $s);
        $s = preg_replace('/\(\s+/', '(', $s);
        $s = preg_replace('/\s+\)/', ')', $s);
        return strtolower(trim($s));
    }

    // 解析 DDL 中目标库的物化视图定义
    public static function parseDdlMaterializedViews(string $content, string $targetDb): array
    {
        $statements = self::splitSqlStatements($content);
        $result = [];
        foreach ($statements as $stmt) {
            if (!preg_match('/CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s+TO\s+(?:\w+\.)?(\w+)\s+AS\s+(SELECT\b.+)/is', $stmt, $match)) {
                continue;
            }
            if ($match[1] !== $targetDb) {
                continue;
            }
            $result[] = ['name' => $match[2], 'toTable' => $match[3], 'selectBody' => $match[4]];
        }
        return $result;
    }
}
