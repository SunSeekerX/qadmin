<?php

namespace app\modules\monitor\database;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\RequiresRoles;

// 数据库浏览控制器（薄壳）。对齐 NestJS MonDatabaseController
// 数据库行浏览=全库读(含凭据表)，锁超管 @RequiresRoles('admin')（对齐 NestJS/Go/Rust，非可授予的 monitor:resource:list）
class DatabaseController
{
    // GET /monitor/database/tables：表清单
    #[RequiresRoles('admin')]
    public function tables(Request $request): Response
    {
        return Result::data(DatabaseService::listTables());
    }

    // GET /monitor/database/columns/{tableName}：列信息
    #[RequiresRoles('admin')]
    public function columns(Request $request, $tableName): Response
    {
        return Result::data(DatabaseService::getColumns((string) $tableName));
    }

    // GET /monitor/database/indexes/{tableName}：索引信息
    #[RequiresRoles('admin')]
    public function indexes(Request $request, $tableName): Response
    {
        return Result::data(DatabaseService::getIndexes((string) $tableName));
    }

    // GET /monitor/database/data/{tableName}：分页数据（query 过滤/排序）
    #[RequiresRoles('admin')]
    public function data(Request $request, $tableName): Response
    {
        $q = $request->get();
        $q = is_array($q) ? $q : [];
        return Result::data(DatabaseService::getTableData((string) $tableName, $q));
    }

    // GET /monitor/database/create-sql/{tableName}：建表语句
    #[RequiresRoles('admin')]
    public function createSql(Request $request, $tableName): Response
    {
        return Result::data(DatabaseService::getCreateSql((string) $tableName));
    }
}
