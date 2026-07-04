<?php

namespace app\modules\monitor\database;

use support\Db;
use app\common\ApiException;
use app\common\Logger;

// 数据库浏览服务（逐行对齐 Go database_service.go）。纯 raw SQL，无 ORM 关系
// 唯一注入面：表名/列名不能绑参，只能反引号拼接；故先 ^[a-zA-Z0-9_]+$ 正则 + information_schema 存在性校验
// 值一律绑参。任何 DB 错误向上抛 ApiException（HTTP200 code500，msg 为原始错误串，对齐 Go Fail(err.Error())）
class DatabaseService
{
    // 表名/列名合法字符：仅字母数字下划线
    private const NAME_REGEX = '/^[a-zA-Z0-9_]+$/';

    // ========== 校验 ==========

    // 验证表名存在于当前库（防注入）。非法 -> 非法表名；不存在 -> 表不存在
    private static function validateTableName(string $tableName): string
    {
        if (!preg_match(self::NAME_REGEX, $tableName)) {
            throw new ApiException('非法表名');
        }
        $rows = self::query(
            'SELECT TABLE_NAME AS name FROM information_schema.TABLES WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?',
            [$tableName]
        );
        if (!$rows) {
            throw new ApiException('表不存在');
        }
        return (string) $rows[0]->name;
    }

    // 验证列名存在于表中（防注入）。非法 -> 非法列名；不存在 -> 列不存在
    private static function validateColumnName(string $tableName, string $columnName): string
    {
        if (!preg_match(self::NAME_REGEX, $columnName)) {
            throw new ApiException('非法列名');
        }
        $rows = self::query(
            'SELECT COLUMN_NAME AS name FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND COLUMN_NAME = ?',
            [$tableName, $columnName]
        );
        if (!$rows) {
            throw new ApiException('列不存在');
        }
        return (string) $rows[0]->name;
    }

    // 主键列（按 ORDINAL_POSITION）。用于稳定分页排序
    private static function getPrimaryKeyColumns(string $tableName): array
    {
        $rows = self::query(
            "SELECT COLUMN_NAME AS name FROM information_schema.KEY_COLUMN_USAGE WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? AND CONSTRAINT_NAME = 'PRIMARY' ORDER BY ORDINAL_POSITION",
            [$tableName]
        );
        return array_map(fn ($r) => (string) $r->name, $rows);
    }

    // ========== ListTables ==========

    // GET /monitor/database/tables：information_schema.TABLES，按表名升序
    // dataLength/indexLength/autoIncrement 字符串化，tableRows 保持数值（对齐 Go TableInfo）
    public static function listTables(): array
    {
        $rows = self::query(
            'SELECT
                TABLE_NAME AS tableName,
                AUTO_INCREMENT AS autoIncrement,
                UPDATE_TIME AS updateTime,
                DATA_LENGTH AS dataLength,
                INDEX_LENGTH AS indexLength,
                ENGINE AS engine,
                TABLE_ROWS AS tableRows,
                TABLE_COMMENT AS tableComment,
                CREATE_TIME AS createTime
            FROM information_schema.TABLES
            WHERE TABLE_SCHEMA = DATABASE()
            ORDER BY TABLE_NAME'
        );
        return array_map(fn ($r) => [
            'tableName' => (string) $r->tableName,
            'autoIncrement' => $r->autoIncrement === null ? null : (string) (int) $r->autoIncrement,
            'updateTime' => $r->updateTime === null ? null : (string) $r->updateTime,
            'dataLength' => (string) (int) ($r->dataLength ?? 0),
            'indexLength' => (string) (int) ($r->indexLength ?? 0),
            'engine' => (string) ($r->engine ?? ''),
            'tableRows' => (int) ($r->tableRows ?? 0),
            'tableComment' => (string) ($r->tableComment ?? ''),
            'createTime' => (string) ($r->createTime ?? ''),
        ], $rows);
    }

    // ========== GetColumns ==========

    // GET /monitor/database/columns/{tableName}：information_schema.COLUMNS，按 ORDINAL_POSITION
    public static function getColumns(string $tableName): array
    {
        $safe = self::validateTableName($tableName);
        $rows = self::query(
            'SELECT
                COLUMN_NAME AS columnName,
                COLUMN_TYPE AS columnType,
                IS_NULLABLE AS isNullable,
                COLUMN_DEFAULT AS columnDefault,
                COLUMN_COMMENT AS columnComment,
                COLUMN_KEY AS columnKey,
                EXTRA AS extra,
                ORDINAL_POSITION AS ordinalPosition
            FROM information_schema.COLUMNS
            WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ?
            ORDER BY ORDINAL_POSITION',
            [$safe]
        );
        return array_map(fn ($r) => [
            'columnName' => (string) $r->columnName,
            'columnType' => (string) $r->columnType,
            'isNullable' => (string) $r->isNullable,
            'columnDefault' => $r->columnDefault === null ? null : (string) $r->columnDefault,
            'columnComment' => (string) ($r->columnComment ?? ''),
            'columnKey' => (string) ($r->columnKey ?? ''),
            'extra' => (string) ($r->extra ?? ''),
            'ordinalPosition' => (int) $r->ordinalPosition,
        ], $rows);
    }

    // ========== GetIndexes ==========

    // GET /monitor/database/indexes/{tableName}：SHOW INDEX 原样返回，仅 Cardinality 字符串化（对齐 NestJS/Go）
    public static function getIndexes(string $tableName): array
    {
        $safe = self::validateTableName($tableName);
        $rows = self::query("SHOW INDEX FROM `$safe`");
        return array_map(function ($r) {
            $arr = (array) $r;
            if (array_key_exists('Cardinality', $arr) && $arr['Cardinality'] !== null) {
                $arr['Cardinality'] = (string) (int) $arr['Cardinality'];
            }
            return $arr;
        }, $rows);
    }

    // ========== GetTableData ==========

    // GET /monitor/database/data/{tableName}：分页 + 可选过滤/排序。返回 {rows,total,columns}
    // 标识符全部经校验后反引号拼接，值全部绑参（唯一注入面，逐行对齐 Go GetTableDataFiltered）
    public static function getTableData(string $tableName, array $q): array
    {
        $safe = self::validateTableName($tableName);

        $pageNum = (int) ($q['pageNum'] ?? 1);
        $pageSize = (int) ($q['pageSize'] ?? 100);
        if ($pageNum < 1) {
            $pageNum = 1;
        }
        if ($pageSize < 1 || $pageSize > 1000) {
            $pageSize = 100;
        }

        $filterColumn = (string) ($q['filterColumn'] ?? '');
        $filterValue = (string) ($q['filterValue'] ?? '');
        $filterMode = (string) ($q['filterMode'] ?? 'like');
        $orderByColumn = (string) ($q['orderByColumn'] ?? '');
        $isAsc = (string) ($q['isAsc'] ?? '');

        // WHERE：仅当列名与值都非空才过滤
        $whereClause = '';
        $whereArgs = [];
        if ($filterColumn !== '' && $filterValue !== '') {
            $safeCol = self::validateColumnName($safe, $filterColumn);
            if ($filterMode === 'exact') {
                $whereClause = "WHERE `$safeCol` = ?";
                $whereArgs[] = $filterValue;
            } else {
                $whereClause = "WHERE `$safeCol` LIKE ?";
                $whereArgs[] = '%' . $filterValue . '%';
            }
        }

        // COUNT
        $countRows = self::query("SELECT COUNT(*) AS c FROM `$safe` $whereClause", $whereArgs);
        $total = (int) ($countRows[0]->c ?? 0);

        // ORDER BY：指定列 -> 该列 + 追加主键列保证稳定；否则纯主键升序；都无则不排序
        $pkCols = self::getPrimaryKeyColumns($safe);
        $orderClause = '';
        if ($orderByColumn !== '') {
            $safeOrderCol = self::validateColumnName($safe, $orderByColumn);
            $direction = $isAsc === 'ascending' ? 'ASC' : 'DESC';
            $orderClause = "ORDER BY `$safeOrderCol` $direction";
            foreach ($pkCols as $pk) {
                if ($pk !== $safeOrderCol) {
                    $orderClause .= ", `$pk` $direction";
                }
            }
        } elseif ($pkCols) {
            $parts = array_map(fn ($pk) => "`$pk` ASC", $pkCols);
            $orderClause = 'ORDER BY ' . implode(', ', $parts);
        }

        // 数据查询
        $offset = ($pageNum - 1) * $pageSize;
        $queryArgs = $whereArgs;
        $queryArgs[] = $pageSize;
        $queryArgs[] = $offset;
        $rows = self::query("SELECT * FROM `$safe` $whereClause $orderClause LIMIT ? OFFSET ?", $queryArgs);
        $rows = array_map(fn ($r) => (array) $r, $rows);

        // 列名：有行取首行键；否则从 information_schema 按位置取
        if ($rows) {
            $columns = array_keys($rows[0]);
        } else {
            $colRows = self::query(
                'SELECT COLUMN_NAME AS name FROM information_schema.COLUMNS WHERE TABLE_SCHEMA = DATABASE() AND TABLE_NAME = ? ORDER BY ORDINAL_POSITION',
                [$safe]
            );
            $columns = array_map(fn ($r) => (string) $r->name, $colRows);
        }

        return ['rows' => $rows, 'total' => $total, 'columns' => $columns];
    }

    // ========== GetCreateSQL ==========

    // GET /monitor/database/create-sql/{tableName}：SHOW CREATE TABLE
    public static function getCreateSql(string $tableName): array
    {
        $safe = self::validateTableName($tableName);
        $rows = self::query("SHOW CREATE TABLE `$safe`");
        $arr = $rows ? (array) $rows[0] : [];
        // SHOW CREATE TABLE 返回列名 "Create Table"（含空格）
        $createSql = (string) ($arr['Create Table'] ?? '');
        return ['tableName' => $safe, 'createSql' => $createSql];
    }

    // raw 查询：DB 错误向上抛 ApiException（msg 为原始错误串，对齐 Go Fail(err.Error())）
    private static function query(string $sql, array $bindings = []): array
    {
        try {
            return Db::select($sql, $bindings);
        } catch (\Throwable $e) {
            Logger::error('database', "查询失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            throw new ApiException($e->getMessage());
        }
    }
}
