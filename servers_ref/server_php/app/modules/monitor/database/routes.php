<?php

use Webman\Route;
use app\modules\monitor\database\DatabaseController;

// 在 config/route.php 的全局前缀 group 内被 require（modules/*/*/routes.php），自动带 /api-php 前缀
// 路由对齐 Go server_go/internal/base/routes.go 的 monitor/database 段
// 字面路径 /tables 先于参数路径注册，避免被 {tableName} 捕获
Route::get('/monitor/database/tables', [DatabaseController::class, 'tables']);
Route::get('/monitor/database/columns/{tableName}', [DatabaseController::class, 'columns']);
Route::get('/monitor/database/indexes/{tableName}', [DatabaseController::class, 'indexes']);
Route::get('/monitor/database/data/{tableName}', [DatabaseController::class, 'data']);
Route::get('/monitor/database/create-sql/{tableName}', [DatabaseController::class, 'createSql']);
