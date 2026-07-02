<?php

namespace app\modules\monitor\clickhouse;

use support\Response;
use app\common\Request;
use app\common\Result;
use app\common\attributes\RequiresPermissions;

// ClickHouse 管理控制器（薄壳）。对齐 NestJS MonClickHouseController
// 权限：查看类 monitor:clickhouse:list；execute-ddl monitor:clickhouse:ddl
// CH 不可用时 Service 抛 ClickHouseUnavailableException，ExceptionHandler 映射 HTTP 503
class ClickhouseController
{
    // GET /monitor/clickhouse/tables：表清单
    #[RequiresPermissions('monitor:clickhouse:list')]
    public function tables(Request $request): Response
    {
        return Result::data(ClickhouseService::getTables());
    }

    // GET /monitor/clickhouse/columns/{tableName}：列信息
    #[RequiresPermissions('monitor:clickhouse:list')]
    public function columns(Request $request, $tableName): Response
    {
        return Result::data(ClickhouseService::getColumns((string) $tableName));
    }

    // GET /monitor/clickhouse/data/{tableName}：分页数据
    #[RequiresPermissions('monitor:clickhouse:list')]
    public function data(Request $request, $tableName): Response
    {
        $q = $request->get();
        $q = is_array($q) ? $q : [];
        return Result::data(ClickhouseService::getTableData((string) $tableName, $q));
    }

    // GET /monitor/clickhouse/create-sql/{tableName}：建表语句
    #[RequiresPermissions('monitor:clickhouse:list')]
    public function createSql(Request $request, $tableName): Response
    {
        return Result::data(ClickhouseService::getCreateSql((string) $tableName));
    }

    // GET /monitor/clickhouse/ddl-content：DDL 文件内容（库名占位已替换）
    #[RequiresPermissions('monitor:clickhouse:list')]
    public function ddlContent(Request $request): Response
    {
        return Result::data(ClickhouseService::getDdlContent());
    }

    // GET /monitor/clickhouse/schema-snapshot：库内实际 schema 快照
    #[RequiresPermissions('monitor:clickhouse:list')]
    public function schemaSnapshot(Request $request): Response
    {
        return Result::data(ClickhouseService::getSchemaSnapshot());
    }

    // GET /monitor/clickhouse/schema-diff：DDL 期望 vs 实际差异
    #[RequiresPermissions('monitor:clickhouse:list')]
    public function schemaDiff(Request $request): Response
    {
        return Result::data(ClickhouseService::getSchemaDiff());
    }

    // POST /monitor/clickhouse/execute-ddl：执行 DDL + 自动补列
    #[RequiresPermissions('monitor:clickhouse:ddl')]
    public function executeDdl(Request $request): Response
    {
        return Result::data(ClickhouseService::executeDdl());
    }
}
