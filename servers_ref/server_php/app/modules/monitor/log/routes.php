<?php

use Webman\Route;
use app\modules\monitor\log\LogController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 字面路径（list/clean/export/unlock）先于 /:operLogIds、/:logininforIds 注册，避免被参数吞掉

// ========== 操作日志 ==========
Route::get('/monitor/operlog/list', [LogController::class, 'operLogList']);
Route::post('/monitor/operlog/export', [LogController::class, 'exportOperlog']);
Route::delete('/monitor/operlog/clean', [LogController::class, 'cleanOperLog']);
Route::delete('/monitor/operlog/{operLogIds}', [LogController::class, 'deleteOperLog']);

// ========== 登录日志 ==========
Route::get('/monitor/logininfor/list', [LogController::class, 'logininforList']);
Route::post('/monitor/logininfor/export', [LogController::class, 'exportLogininfor']);
Route::delete('/monitor/logininfor/clean', [LogController::class, 'cleanLogininfor']);
Route::delete('/monitor/logininfor/{logininforIds}', [LogController::class, 'deleteLogininfor']);
