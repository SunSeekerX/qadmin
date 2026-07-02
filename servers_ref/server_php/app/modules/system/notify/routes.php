<?php

use Webman\Route;
use app\modules\system\notify\NotifyController;

// 在 config/route.php 全局前缀 group 内被 require，自动带 /api-php 前缀
// 具体路由必须在参数路由（/{id} /{ids}）之前注册，避免被参数路由捕获

// 模板管理
Route::get('/system/notify/template/list', [NotifyController::class, 'templateList']);
Route::post('/system/notify/template', [NotifyController::class, 'addTemplate']);
Route::put('/system/notify/template', [NotifyController::class, 'updateTemplate']);
Route::get('/system/notify/template/{id}', [NotifyController::class, 'templateDetail']);
Route::delete('/system/notify/template/{ids}', [NotifyController::class, 'deleteTemplate']);
Route::post('/system/notify/send-test', [NotifyController::class, 'sendTest']);

// 我的消息
Route::get('/system/notify/message/my-list', [NotifyController::class, 'myList']);
Route::get('/system/notify/message/unread-count', [NotifyController::class, 'unreadCount']);
Route::put('/system/notify/message/read', [NotifyController::class, 'read']);
Route::put('/system/notify/message/read-all', [NotifyController::class, 'readAll']);
Route::delete('/system/notify/message/{ids}', [NotifyController::class, 'deleteMessage']);
