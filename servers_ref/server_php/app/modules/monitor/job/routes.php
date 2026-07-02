<?php

use Webman\Route;
use app\modules\monitor\job\JobController;

// 在 config/route.php 全局前缀 group 内被 require，自动带 /api-php。字面段先于参数段注册
Route::post('/monitor/job', [JobController::class, 'add']);
Route::get('/monitor/job/list', [JobController::class, 'list']);
Route::put('/monitor/job', [JobController::class, 'update']);
Route::put('/monitor/job/run', [JobController::class, 'run']);
Route::put('/monitor/job/changeStatus', [JobController::class, 'changeStatus']);
Route::post('/monitor/job/export', [JobController::class, 'export']);
Route::get('/monitor/job/{jobId:\d+}', [JobController::class, 'one']);
Route::delete('/monitor/job/{jobIds:[\d,]+}', [JobController::class, 'delete']);

Route::get('/monitor/jobLog/list', [JobController::class, 'logList']);
Route::delete('/monitor/jobLog/clean', [JobController::class, 'logClean']);
Route::post('/monitor/jobLog/export', [JobController::class, 'logExport']);
Route::delete('/monitor/jobLog/{jobLogIds:[\d,]+}', [JobController::class, 'logDelete']);
