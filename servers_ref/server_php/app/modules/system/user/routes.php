<?php

use Webman\Route;
use app\modules\system\user\UserController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 路由顺序：具体/更长路由须在 {userId} 通配之前，否则会被通配抢匹配
Route::get('/system/user/list', [UserController::class, 'list']);
Route::get('/system/user', [UserController::class, 'getPostAndRole']);
Route::get('/system/user/profile', [UserController::class, 'profile']);
Route::put('/system/user/profile', [UserController::class, 'updataProfile']);
Route::put('/system/user/profile/updatePwd', [UserController::class, 'updateSelfPwd']);
Route::post('/system/user/profile/avatar', [UserController::class, 'avatar']);
Route::get('/system/user/pref/pagination', [UserController::class, 'paginationPref']);
Route::put('/system/user/pref/pagination', [UserController::class, 'updatePaginationPref']);
Route::post('/system/user/export', [UserController::class, 'export']);
Route::post('/system/user/importTemplate', [UserController::class, 'importTemplate']);
Route::post('/system/user/importData', [UserController::class, 'importData']);
Route::put('/system/user/resetPwd', [UserController::class, 'resetPwd']);
Route::put('/system/user/authRole', [UserController::class, 'updateAuthRole']);
Route::get('/system/user/authRole/{userId}', [UserController::class, 'authRole']);
Route::put('/system/user/changeStatus', [UserController::class, 'changeStatus']);
Route::post('/system/user', [UserController::class, 'add']);
Route::put('/system/user', [UserController::class, 'update']);
Route::get('/system/user/{userId}', [UserController::class, 'one']);
Route::delete('/system/user/{userIds}', [UserController::class, 'delete']);
