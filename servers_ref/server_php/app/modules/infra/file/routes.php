<?php

use Webman\Route;
use app\modules\infra\file\FileController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 路由顺序（对齐 NestJS controller 声明序）：config/* 与具体段须在裸 {ids} 删除前注册，避免被参数路由捕获
Route::post('/infra/file/upload', [FileController::class, 'upload']);
Route::get('/infra/file/download/{id}', [FileController::class, 'download']);

Route::get('/infra/file/config/list', [FileController::class, 'configList']);
Route::post('/infra/file/config', [FileController::class, 'addConfig']);
Route::put('/infra/file/config', [FileController::class, 'updateConfig']);
Route::put('/infra/file/config/{id}/master', [FileController::class, 'setMaster']);
Route::delete('/infra/file/config/{ids}', [FileController::class, 'deleteConfig']);

Route::get('/infra/file/list', [FileController::class, 'list']);
Route::delete('/infra/file/{ids}', [FileController::class, 'delete']);
