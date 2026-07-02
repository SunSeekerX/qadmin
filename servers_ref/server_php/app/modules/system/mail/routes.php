<?php

use Webman\Route;
use app\modules\system\mail\MailController;

// 在 config/route.php 的全局前缀 group 内被 require（modules/*/*/routes.php glob 命中），自动带 /api-php 前缀
// 字面路由（/account/list /account/enabled-list /template/list /log/list）必须在参数路由（/account/{id} 等）之前注册，避免被参数路由捕获

// ========== 账号 ==========
Route::get('/system/mail/account/list', [MailController::class, 'accountList']);
Route::get('/system/mail/account/enabled-list', [MailController::class, 'accountEnabledList']);
Route::post('/system/mail/account', [MailController::class, 'addAccount']);
Route::put('/system/mail/account', [MailController::class, 'updateAccount']);
Route::get('/system/mail/account/{id}', [MailController::class, 'accountDetail']);
Route::delete('/system/mail/account/{ids}', [MailController::class, 'deleteAccount']);

// ========== 模板 ==========
Route::get('/system/mail/template/list', [MailController::class, 'templateList']);
Route::post('/system/mail/template', [MailController::class, 'addTemplate']);
Route::put('/system/mail/template', [MailController::class, 'updateTemplate']);
Route::get('/system/mail/template/{id}', [MailController::class, 'templateDetail']);
Route::delete('/system/mail/template/{ids}', [MailController::class, 'deleteTemplate']);

// ========== 日志 / 发送 ==========
Route::get('/system/mail/log/list', [MailController::class, 'logList']);
Route::post('/system/mail/send-test', [MailController::class, 'sendTest']);
