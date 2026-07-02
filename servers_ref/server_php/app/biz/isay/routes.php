<?php

use Webman\Route;
use app\biz\isay\IsayController;

// 在 config/route.php 的全局前缀 group 内被 require（biz/*/routes.php glob），自动带 /api-php 前缀
// 路由顺序：静态路由（public/list）必须在 {id} 之前注册，避免被参数路由捕获

// 公开：随言列表（无需 JWT，#[PublicRoute] 放行）
Route::get('/isay/public', [IsayController::class, 'publicList']);

// 后台分页（静态路由先于 /isay/{id}）
Route::get('/isay/list', [IsayController::class, 'list']);

Route::post('/isay', [IsayController::class, 'add']);
Route::put('/isay', [IsayController::class, 'update']);

Route::get('/isay/{id}', [IsayController::class, 'one']);
Route::delete('/isay/{ids}', [IsayController::class, 'delete']);
