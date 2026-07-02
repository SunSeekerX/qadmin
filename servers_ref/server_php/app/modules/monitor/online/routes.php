<?php

use Webman\Route;
use app\modules\monitor\online\OnlineController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 字面 /list 先于贪婪 {tokenKey} 注册，避免被吞掉
Route::get('/monitor/online/list', [OnlineController::class, 'list']);
// tokenKey 是完整在线 key（含冒号，如 admin:online:token:1:9f3a2b1c），用 .+ 贪婪捕获整段不拆分
Route::delete('/monitor/online/{tokenKey:.+}', [OnlineController::class, 'delete']);
