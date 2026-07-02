<?php

use Webman\Route;
use app\modules\system\notice\NoticeController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// list 字面量路由必须在 {noticeId} 通配前注册，避免被吞
Route::get('/system/notice/list', [NoticeController::class, 'list']);
Route::get('/system/notice/{noticeId:\d+}', [NoticeController::class, 'one']);
Route::post('/system/notice', [NoticeController::class, 'add']);
Route::put('/system/notice', [NoticeController::class, 'update']);
Route::delete('/system/notice/{noticeIds}', [NoticeController::class, 'delete']);
