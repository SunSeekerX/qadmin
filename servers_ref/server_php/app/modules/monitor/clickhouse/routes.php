<?php

use Webman\Route;
use app\modules\monitor\clickhouse\ClickhouseController;

// 在 config/route.php 全局前缀 group 内被 glob 加载（modules/*/*/routes.php），自动带 /api-php 前缀
// 路由对齐 NestJS MonClickHouseController（@Controller('monitor/clickhouse')）
// 字面路径（tables/ddl-content/schema-* /execute-ddl）先于 {tableName} 参数路径注册，避免被捕获
Route::get('/monitor/clickhouse/tables', [ClickhouseController::class, 'tables']);
Route::get('/monitor/clickhouse/ddl-content', [ClickhouseController::class, 'ddlContent']);
Route::get('/monitor/clickhouse/schema-snapshot', [ClickhouseController::class, 'schemaSnapshot']);
Route::get('/monitor/clickhouse/schema-diff', [ClickhouseController::class, 'schemaDiff']);
Route::post('/monitor/clickhouse/execute-ddl', [ClickhouseController::class, 'executeDdl']);
Route::get('/monitor/clickhouse/columns/{tableName}', [ClickhouseController::class, 'columns']);
Route::get('/monitor/clickhouse/data/{tableName}', [ClickhouseController::class, 'data']);
Route::get('/monitor/clickhouse/create-sql/{tableName}', [ClickhouseController::class, 'createSql']);
