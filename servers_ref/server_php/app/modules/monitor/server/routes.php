<?php

use Webman\Route;
use app\modules\monitor\server\ServerController;

// 在 config/route.php 的全局前缀 group 内被 require（modules/*/*/routes.php），自动带 /api-php 前缀
// 路由对齐 NestJS mon_server.controller —— 单端点，字面路径无歧义
Route::get('/monitor/server', [ServerController::class, 'data']);
