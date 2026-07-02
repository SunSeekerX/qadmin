<?php

use Webman\Route;
use app\modules\infra\doc\DocController;

// 在 config/route.php 全局前缀 group 内被 require，自动带 {prefix} 前缀
// 实际路径为 {prefix}/swagger-ui 与 {prefix}/openapi.json（如 /api-php/swagger-ui）
// 两个处理器均 #[PublicRoute] 免登录；仅 Env::isOpenDoc() 为真时返回内容，否则 404
Route::get('/swagger-ui', [DocController::class, 'ui']);
Route::get('/openapi.json', [DocController::class, 'openapi']);
