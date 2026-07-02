<?php

namespace app\modules\tool\gen;

use support\Db;
use app\common\ApiException;

// 代码生成服务：静态方法 + query builder，information_schema 走原始 SQL，关联在代码里拼，无 ORM 关系
// 逐行对齐 server/src/modules/tool/gen/gen.service.ts
class GenService
{
    // gen_table 列（snake -> camelCase 别名），排除 version（NestJS @VersionColumn select:false）
    private const TABLE_COLS = [
        'table_id AS tableId', 'table_name AS tableName', 'table_comment AS tableComment',
        'class_name AS className', 'tpl_category AS tplCategory', 'package_name AS packageName',
        'module_name AS moduleName', 'business_name AS businessName', 'function_name AS functionName',
        'function_author AS functionAuthor', 'gen_type AS genType', 'gen_path AS genPath',
        'parent_menu_id AS parentMenuId', 'tree_code AS treeCode', 'tree_parent_code AS treeParentCode',
        'tree_name AS treeName', 'sub_table_name AS subTableName', 'sub_table_fk_name AS subTableFkName',
        'create_by AS createBy', 'create_time AS createTime', 'update_by AS updateBy',
        'update_time AS updateTime', 'remark',
    ];

    // gen_table_column 列（snake -> camelCase 别名），排除 version
    private const COLUMN_COLS = [
        'column_id AS columnId', 'table_id AS tableId', 'column_name AS columnName',
        'column_comment AS columnComment', 'column_type AS columnType', 'java_type AS javaType',
        'java_field AS javaField', 'is_pk AS isPk', 'is_increment AS isIncrement',
        'is_required AS isRequired', 'is_insert AS isInsert', 'is_edit AS isEdit',
        'is_list AS isList', 'is_query AS isQuery', 'query_type AS queryType',
        'html_type AS htmlType', 'dict_type AS dictType', 'sort',
        'create_by AS createBy', 'create_time AS createTime', 'update_by AS updateBy',
        'update_time AS updateTime', 'remark',
    ];

    // information_schema 查询用的库名（与 NestJS kiwi.env.dbDatabase 同源）
    private static function dbName(): string
    {
        return (string) (getenv('DB_DATABASE') ?: 'qadmin_dev');
    }

    // 已导入的生成表分页（findAndCount：rows + count），take=0 复刻 TypeORM LIMIT 0 返回空 rows
    public static function list(?string $tableName, ?string $tableComment, int $skip, int $take): array
    {
        $build = function () use ($tableName, $tableComment) {
            $q = Db::table('gen_table');
            if ($tableName !== null && $tableName !== '') {
                $q->where('table_name', 'like', '%' . $tableName . '%');
            }
            if ($tableComment !== null && $tableComment !== '') {
                $q->where('table_comment', 'like', '%' . $tableComment . '%');
            }
            return $q;
        };
        $total = (int) $build()->count();
        if ($take <= 0) {
            return ['rows' => [], 'total' => $total];
        }
        $rows = $build()->orderByDesc('table_id')->offset($skip)->limit($take)->get(self::TABLE_COLS)->all();
        return ['rows' => array_map([self::class, 'mapTableRow'], $rows), 'total' => $total];
    }

    // 数据库中尚未导入的表（读 information_schema，手动分页）。take 缺省回退 10（与 list 的 0 不同，复刻源码 || 10）
    public static function listDbTables(?string $tableName, ?string $tableComment, int $skip, int $take): array
    {
        $params = [self::dbName()];
        $sql = 'SELECT table_name AS tableName, table_comment AS tableComment, create_time AS createTime '
            . 'FROM information_schema.tables '
            . "WHERE table_schema = ? AND table_name NOT IN ('gen_table', 'gen_table_column') "
            . 'AND table_name NOT IN (SELECT table_name FROM gen_table)';
        if ($tableName !== null && $tableName !== '') {
            $sql .= ' AND table_name LIKE ?';
            $params[] = '%' . $tableName . '%';
        }
        if ($tableComment !== null && $tableComment !== '') {
            $sql .= ' AND table_comment LIKE ?';
            $params[] = '%' . $tableComment . '%';
        }
        $sql .= ' ORDER BY create_time DESC';
        $all = Db::select($sql, $params);
        $skip = $skip ?: 0;
        $take = $take ?: 10;
        $slice = array_slice($all, $skip, $take);
        return [
            'rows' => array_map(fn ($r) => [
                'tableName' => $r->tableName,
                'tableComment' => $r->tableComment,
                'createTime' => self::toIso($r->createTime),
            ], $slice),
            'total' => count($all),
        ];
    }

    // 表 + 字段详情（columns 按 sort ASC）
    public static function getInfo(int $tableId): array
    {
        $row = Db::table('gen_table')->where('table_id', $tableId)->first(self::TABLE_COLS);
        if (!$row) {
            throw new ApiException('生成配置不存在');
        }
        $table = self::mapTableRow($row);
        $table['columns'] = self::findColumns($tableId);
        return $table;
    }

    // 导入表（从 DB 读结构，建 gen_table + gen_table_column）
    public static function importTables(array $tableNames): void
    {
        $now = gmdate('Y-m-d H:i:s');
        foreach ($tableNames as $tableName) {
            $exist = Db::table('gen_table')->where('table_name', $tableName)->first();
            if ($exist) {
                continue;
            }
            $metaRows = Db::select(
                'SELECT table_comment AS tableComment FROM information_schema.tables WHERE table_schema = ? AND table_name = ?',
                [self::dbName(), $tableName]
            );
            $tableComment = (isset($metaRows[0]) && $metaRows[0]->tableComment) ? $metaRows[0]->tableComment : '';
            $businessName = GenUtils::toCamelCase(GenUtils::stripTablePrefix($tableName));
            $tableId = Db::table('gen_table')->insertGetId([
                'table_name' => $tableName,
                'table_comment' => $tableComment,
                'class_name' => GenUtils::toPascalCase(GenUtils::stripTablePrefix($tableName)),
                'business_name' => $businessName,
                'module_name' => 'system',
                'function_name' => $tableComment ?: $businessName,
                'function_author' => '',
                'tpl_category' => 'crud',
                'package_name' => '',
                'gen_type' => '0',
                'gen_path' => '/',
                'tree_code' => '',
                'tree_parent_code' => '',
                'tree_name' => '',
                'sub_table_name' => '',
                'sub_table_fk_name' => '',
                'create_time' => $now,
                'update_time' => $now,
            ]);
            $dbCols = self::readDbColumns($tableName);
            $rows = [];
            foreach ($dbCols as $idx => $col) {
                $rows[] = self::buildColumnRow((int) $tableId, $col, $idx + 1, $now);
            }
            if ($rows) {
                Db::table('gen_table_column')->insert($rows);
            }
        }
    }

    // 修改生成配置（表字段 + 各列配置）。表行只写白名单字段，列只更新白名单字段
    public static function update(array $dto): void
    {
        $tableId = (int) ($dto['tableId'] ?? 0);
        $exist = Db::table('gen_table')->where('table_id', $tableId)->first();
        if (!$exist) {
            throw new ApiException('生成配置不存在');
        }
        $now = gmdate('Y-m-d H:i:s');
        // 表行白名单：camelCase dto 键 -> snake 列。缺省键不写（复刻 TypeORM 跳过 undefined），值透传不二次校验
        $tableMap = [
            'tableComment' => 'table_comment', 'className' => 'class_name', 'functionName' => 'function_name',
            'functionAuthor' => 'function_author', 'remark' => 'remark', 'genType' => 'gen_type',
            'genPath' => 'gen_path', 'moduleName' => 'module_name', 'businessName' => 'business_name',
            'packageName' => 'package_name', 'parentMenuId' => 'parent_menu_id', 'tplCategory' => 'tpl_category',
            'treeCode' => 'tree_code', 'treeName' => 'tree_name', 'treeParentCode' => 'tree_parent_code',
            'subTableName' => 'sub_table_name', 'subTableFkName' => 'sub_table_fk_name',
        ];
        $tableUpdate = ['update_time' => $now];
        foreach ($tableMap as $field => $column) {
            if (array_key_exists($field, $dto)) {
                $tableUpdate[$column] = $dto[$field];
            }
        }
        Db::table('gen_table')->where('table_id', $tableId)->update($tableUpdate);
        $columns = $dto['columns'] ?? [];
        if (!is_array($columns)) {
            $columns = [];
        }
        // 列白名单：camelCase -> snake；逐条 UPDATE（与 NestJS 一致，N=列数有界），columnId 为空则跳过，缺省键不写
        $columnMap = [
            'columnComment' => 'column_comment', 'javaType' => 'java_type', 'javaField' => 'java_field',
            'isInsert' => 'is_insert', 'isEdit' => 'is_edit', 'isList' => 'is_list', 'isQuery' => 'is_query',
            'isRequired' => 'is_required', 'queryType' => 'query_type', 'htmlType' => 'html_type',
            'dictType' => 'dict_type', 'sort' => 'sort',
        ];
        foreach ($columns as $col) {
            if (!is_array($col)) {
                continue;
            }
            $columnId = $col['columnId'] ?? null;
            if (!$columnId) {
                continue;
            }
            $colUpdate = ['update_time' => $now];
            foreach ($columnMap as $field => $column) {
                if (array_key_exists($field, $col)) {
                    $colUpdate[$column] = $col[$field];
                }
            }
            Db::table('gen_table_column')->where('column_id', (int) $columnId)->update($colUpdate);
        }
    }

    // 删除生成配置（表 + 字段），程序级级联，两条 IN 删除
    public static function delete(array $tableIds): void
    {
        $ids = array_values(array_filter(array_map('intval', $tableIds), fn ($v) => $v > 0));
        if (!$ids) {
            return;
        }
        Db::table('gen_table')->whereIn('table_id', $ids)->delete();
        Db::table('gen_table_column')->whereIn('table_id', $ids)->delete();
    }

    // 预览：返回 { 相对路径: 源码 }
    public static function preview(int $tableId): array
    {
        $table = self::getInfo($tableId);
        return GenTemplates::renderAll($table, $table['columns'] ?? []);
    }

    // 生成到磁盘：gen_type=1 写 genPath，否则写 <base>/codegen-output/<业务名>
    public static function genCode(string $tableName): array
    {
        $row = Db::table('gen_table')->where('table_name', $tableName)->first(self::TABLE_COLS);
        if (!$row) {
            throw new ApiException('未导入该表，请先导入');
        }
        $table = self::mapTableRow($row);
        $table['columns'] = self::findColumns((int) $table['tableId']);
        $files = GenTemplates::renderAll($table, $table['columns']);
        $outDir = ($table['genType'] === '1' && !empty($table['genPath']) && $table['genPath'] !== '/')
            ? $table['genPath']
            : base_path() . '/codegen-output/' . ($table['businessName'] ?: 'gen');
        foreach ($files as $rel => $content) {
            $full = $outDir . '/' . $rel;
            $dir = dirname($full);
            if (!is_dir($dir)) {
                mkdir($dir, 0777, true);
            }
            file_put_contents($full, $content);
        }
        // WSL/NTFS 多实例共访权限漂移，统一最开放值
        @chmod($outDir, 0777);
        return ['path' => $outDir];
    }

    // 同步数据库：新增列补入，删除列移除，已有列配置保留
    public static function synchDb(string $tableName): void
    {
        $row = Db::table('gen_table')->where('table_name', $tableName)->first(['table_id AS tableId']);
        if (!$row) {
            throw new ApiException('未导入该表');
        }
        $tableId = (int) $row->tableId;
        $dbCols = self::readDbColumns($tableName);
        $existing = self::findColumns($tableId);
        $existingNames = array_map(fn ($c) => $c['columnName'], $existing);
        $dbNames = array_map(fn ($c) => $c->columnName, $dbCols);
        $now = gmdate('Y-m-d H:i:s');
        // 新增：DB 有但配置无
        $toAdd = [];
        $addIdx = 0;
        foreach ($dbCols as $col) {
            if (!in_array($col->columnName, $existingNames, true)) {
                $toAdd[] = self::buildColumnRow($tableId, $col, count($existing) + $addIdx + 1, $now);
                $addIdx++;
            }
        }
        if ($toAdd) {
            Db::table('gen_table_column')->insert($toAdd);
        }
        // 删除：配置有但 DB 无
        $removeIds = [];
        foreach ($existing as $col) {
            if (!in_array($col['columnName'], $dbNames, true)) {
                $removeIds[] = (int) $col['columnId'];
            }
        }
        if ($removeIds) {
            Db::table('gen_table_column')->whereIn('column_id', $removeIds)->delete();
        }
    }

    // 读取某表的列结构（information_schema）
    private static function readDbColumns(string $tableName): array
    {
        return Db::select(
            'SELECT column_name AS columnName, column_comment AS columnComment, column_type AS columnType, '
            . 'is_nullable AS isNullable, column_key AS columnKey, extra AS extra '
            . 'FROM information_schema.columns WHERE table_schema = ? AND table_name = ? ORDER BY ordinal_position',
            [self::dbName(), $tableName]
        );
    }

    // gen_table_column 行（按 sort ASC，camelCase 数组）
    private static function findColumns(int $tableId): array
    {
        $rows = Db::table('gen_table_column')->where('table_id', $tableId)->orderBy('sort', 'asc')->get(self::COLUMN_COLS)->all();
        return array_map([self::class, 'mapColumnRow'], $rows);
    }

    // DB 列 → gen_table_column 插入行（含默认勾选/类型推断），对齐 buildColumn
    private static function buildColumnRow(int $tableId, object $dbCol, int $sort, string $now): array
    {
        $columnType = (string) ($dbCol->columnType ?? '');
        $columnName = (string) ($dbCol->columnName ?? '');
        $javaType = GenUtils::mysqlToJavaType($columnType);
        $isPk = ($dbCol->columnKey ?? '') === 'PRI' ? '1' : '0';
        $isBase = GenUtils::isBaseColumn($columnName);
        return [
            'table_id' => $tableId,
            'column_name' => $columnName,
            'column_comment' => (string) ($dbCol->columnComment ?? '') ?: '',
            'column_type' => $columnType,
            'java_type' => $javaType,
            'java_field' => GenUtils::toCamelCase($columnName),
            'is_pk' => $isPk,
            'is_increment' => str_contains((string) ($dbCol->extra ?? ''), 'auto_increment') ? '1' : '0',
            'is_required' => ($dbCol->isNullable ?? '') === 'NO' && $isPk !== '1' && !$isBase ? '1' : '0',
            'is_insert' => $isPk === '1' ? '0' : '1',
            'is_edit' => ($isPk === '1' || $isBase) ? '0' : '1',
            'is_list' => $isBase ? '0' : '1',
            'is_query' => '0',
            'query_type' => 'EQ',
            'html_type' => GenUtils::inferHtmlType($columnName, $javaType, GenUtils::isTextType($columnType)),
            'dict_type' => '',
            'sort' => $sort,
            'create_time' => $now,
            'update_time' => $now,
        ];
    }

    // gen_table 行：补 columns 输出键 + 时间 ISO 化
    private static function mapTableRow(object $row): array
    {
        return [
            'tableId' => $row->tableId,
            'tableName' => $row->tableName,
            'tableComment' => $row->tableComment,
            'className' => $row->className,
            'tplCategory' => $row->tplCategory,
            'packageName' => $row->packageName,
            'moduleName' => $row->moduleName,
            'businessName' => $row->businessName,
            'functionName' => $row->functionName,
            'functionAuthor' => $row->functionAuthor,
            'genType' => $row->genType,
            'genPath' => $row->genPath,
            'parentMenuId' => $row->parentMenuId,
            'treeCode' => $row->treeCode,
            'treeParentCode' => $row->treeParentCode,
            'treeName' => $row->treeName,
            'subTableName' => $row->subTableName,
            'subTableFkName' => $row->subTableFkName,
            'createTime' => self::toIso($row->createTime),
            'updateTime' => self::toIso($row->updateTime),
            'createBy' => $row->createBy,
            'updateBy' => $row->updateBy,
            'remark' => $row->remark,
        ];
    }

    // gen_table_column 行：camelCase（不含 version），时间 ISO 化
    private static function mapColumnRow(object $row): array
    {
        return [
            'columnId' => $row->columnId,
            'tableId' => $row->tableId,
            'columnName' => $row->columnName,
            'columnComment' => $row->columnComment,
            'columnType' => $row->columnType,
            'javaType' => $row->javaType,
            'javaField' => $row->javaField,
            'isPk' => $row->isPk,
            'isIncrement' => $row->isIncrement,
            'isRequired' => $row->isRequired,
            'isInsert' => $row->isInsert,
            'isEdit' => $row->isEdit,
            'isList' => $row->isList,
            'isQuery' => $row->isQuery,
            'queryType' => $row->queryType,
            'htmlType' => $row->htmlType,
            'dictType' => $row->dictType,
            'sort' => $row->sort,
            'createTime' => self::toIso($row->createTime),
            'updateTime' => self::toIso($row->updateTime),
            'createBy' => $row->createBy,
            'updateBy' => $row->updateBy,
            'remark' => $row->remark,
        ];
    }

    // DB datetime -> ISO-8601 毫秒 + Z（对齐 TypeORM Date.toJSON，与其他模块 toIso 一致）
    private static function toIso(?string $dt): ?string
    {
        if (!$dt) {
            return null;
        }
        $t = strtotime($dt . ' UTC');
        $ms = 0;
        if (str_contains($dt, '.')) {
            $frac = substr(strrchr($dt, '.'), 1);
            $ms = (int) substr(str_pad($frac, 3, '0'), 0, 3);
        }
        return gmdate('Y-m-d\TH:i:s', $t) . sprintf('.%03dZ', $ms);
    }
}
