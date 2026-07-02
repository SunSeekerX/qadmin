<?php

use Webman\Route;
use app\modules\system\sensitive_word\SensitiveWordController;

// 在 config/route.php 全局前缀 group 内被 require，自动带 /api-php 前缀
// URL 用连字符 sensitive-word（表名是下划线 sensitive_word）
// 具体路由（/list /test）必须先于参数路由（/{id} /{ids}）注册，避免 list 被当作 id=list
Route::get('/system/sensitive-word/list', [SensitiveWordController::class, 'list']);
Route::post('/system/sensitive-word/test', [SensitiveWordController::class, 'test']);
Route::post('/system/sensitive-word', [SensitiveWordController::class, 'add']);
Route::put('/system/sensitive-word', [SensitiveWordController::class, 'update']);
Route::get('/system/sensitive-word/{id}', [SensitiveWordController::class, 'one']);
Route::delete('/system/sensitive-word/{ids}', [SensitiveWordController::class, 'delete']);
