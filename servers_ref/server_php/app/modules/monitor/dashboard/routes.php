<?php

use Webman\Route;
use app\modules\monitor\dashboard\DashboardController;

// 在 config/route.php 的全局前缀 group 内被 require（modules/*/*/routes.php），自动带 /api-php 前缀
// 路由对齐 NestJS mon_dashboard.controller —— 单端点聚合，字面路径无歧义
Route::get('/monitor/dashboard', [DashboardController::class, 'getAll']);
