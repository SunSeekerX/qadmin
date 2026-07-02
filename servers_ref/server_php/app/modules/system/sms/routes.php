<?php

use Webman\Route;
use app\modules\system\sms\SmsController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 注册顺序敏感：静态段（list/enabled-list）必须先于动态段 {id}，且动态段加正则约束避免吞掉静态路径
// 渠道：channel/list、channel/enabled-list -> channel/{id:\d+}、channel/{ids:[\d,]+}
// 模板：template/list -> template/{id:\d+}、template/{ids:[\d,]+}

// ---- 渠道 ----
Route::get('/system/sms/channel/list', [SmsController::class, 'channelList']);
Route::get('/system/sms/channel/enabled-list', [SmsController::class, 'channelEnabledList']);
Route::get('/system/sms/channel/{id:\d+}', [SmsController::class, 'channelDetail']);
Route::post('/system/sms/channel', [SmsController::class, 'addChannel']);
Route::put('/system/sms/channel', [SmsController::class, 'updateChannel']);
Route::delete('/system/sms/channel/{ids:[\d,]+}', [SmsController::class, 'deleteChannel']);

// ---- 模板 ----
Route::get('/system/sms/template/list', [SmsController::class, 'templateList']);
Route::get('/system/sms/template/{id:\d+}', [SmsController::class, 'templateDetail']);
Route::post('/system/sms/template', [SmsController::class, 'addTemplate']);
Route::put('/system/sms/template', [SmsController::class, 'updateTemplate']);
Route::delete('/system/sms/template/{ids:[\d,]+}', [SmsController::class, 'deleteTemplate']);

// ---- 日志 / 发送 ----
Route::get('/system/sms/log/list', [SmsController::class, 'logList']);
Route::post('/system/sms/send-test', [SmsController::class, 'sendTest']);
