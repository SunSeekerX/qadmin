<?php

use Webman\Route;
use app\modules\login\LoginController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
Route::get('/captchaImage', [LoginController::class, 'captchaImage']);
Route::get('/check-captcha-required', [LoginController::class, 'checkCaptchaRequired']);
Route::post('/login', [LoginController::class, 'login']);
Route::post('/logout', [LoginController::class, 'logout']);
Route::post('/session/heartbeat', [LoginController::class, 'sessionHeartbeat']);
Route::get('/getInfo', [LoginController::class, 'getInfo']);
Route::get('/getRouters', [LoginController::class, 'getRouters']);
