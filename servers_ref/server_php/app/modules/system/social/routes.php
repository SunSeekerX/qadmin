<?php

use Webman\Route;
use app\modules\system\social\SocialController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 注册顺序敏感：静态段路由先于动态段路由，client/list 与 client/{id} 用正则约束区分
// authorize-url / login 公开（#[PublicRoute] 跳 JWT）；bind/unbind/my-binds 仅需登录态；client/* 需权限
Route::get('/system/social/authorize-url', [SocialController::class, 'authorizeUrl']);
Route::post('/system/social/login', [SocialController::class, 'login']);
Route::post('/system/social/bind', [SocialController::class, 'bind']);
Route::delete('/system/social/unbind/{type}', [SocialController::class, 'unbind']);
Route::get('/system/social/my-binds', [SocialController::class, 'myBinds']);

// 客户端配置（client/list 必须先于 client/{id}）
Route::get('/system/social/client/list', [SocialController::class, 'clientList']);
Route::post('/system/social/client', [SocialController::class, 'addClient']);
Route::put('/system/social/client', [SocialController::class, 'updateClient']);
Route::get('/system/social/client/{id:\d+}', [SocialController::class, 'clientDetail']);
Route::delete('/system/social/client/{ids:[\d,]+}', [SocialController::class, 'deleteClient']);
