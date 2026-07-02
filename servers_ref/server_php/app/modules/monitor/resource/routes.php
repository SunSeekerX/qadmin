<?php

use Webman\Route;
use app\modules\monitor\resource\ResourceController;

// 在 config/route.php 的全局前缀 group 内被 require（modules/*/*/routes.php），自动带 /api-php 前缀
// 路由对齐 Go server_go/internal/base/routes.go 的 monitor/resource 段
// /table-sizes/trend 先于 /table-sizes，/redis-memory/history 先于 /redis-memory（字面更长者先注册避免歧义）
Route::get('/monitor/resource/table-sizes/trend', [ResourceController::class, 'tableSizesTrend']);
Route::get('/monitor/resource/table-sizes', [ResourceController::class, 'tableSizes']);
Route::get('/monitor/resource/redis-memory/history', [ResourceController::class, 'redisMemoryHistory']);
Route::get('/monitor/resource/redis-memory', [ResourceController::class, 'redisMemory']);
