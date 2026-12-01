<?php

use Webman\Route;
use app\modules\monitor\worker\WorkerController;

// 在 config/route.php 的全局前缀 group 内被 require（modules/*/*/routes.php），自动带 /api-php 前缀
// 路由对齐 Go server_go monitor/worker 段与 server_py mon_worker_router
// 均为字面路径，无通配，注册顺序无歧义
Route::get('/monitor/worker/list', [WorkerController::class, 'list']);
Route::get('/monitor/dashboard/worker-stream', [WorkerController::class, 'stream']);
Route::get('/monitor/worker/metrics', [WorkerController::class, 'metrics']);
Route::get('/monitor/worker/trends', [WorkerController::class, 'trends']);
