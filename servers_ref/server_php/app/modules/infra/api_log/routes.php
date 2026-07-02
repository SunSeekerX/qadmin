<?php

use Webman\Route;
use app\modules\infra\api_log\ApiLogController;

// 在 config/route.php 全局前缀 group 内被 require，自动带 {prefix} 前缀
// 控制器基址 infra/api-log，对齐 NestJS @Controller('infra/api-log')
Route::get('/infra/api-log/access/list', [ApiLogController::class, 'accessList']);
Route::get('/infra/api-log/error/list', [ApiLogController::class, 'errorList']);
Route::delete('/infra/api-log/access/clean', [ApiLogController::class, 'clean']);
Route::put('/infra/api-log/error/{id}/process', [ApiLogController::class, 'process']);
