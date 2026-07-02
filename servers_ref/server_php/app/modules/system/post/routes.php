<?php

use Webman\Route;
use app\modules\system\post\PostController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 具体路由（/list /export）必须在参数路由（/{postId} /{postIds}）之前注册，避免被参数路由捕获
Route::get('/system/post/list', [PostController::class, 'list']);
Route::post('/system/post/export', [PostController::class, 'export']);
Route::post('/system/post', [PostController::class, 'add']);
Route::put('/system/post', [PostController::class, 'update']);
Route::get('/system/post/{postId}', [PostController::class, 'one']);
Route::delete('/system/post/{postIds}', [PostController::class, 'delete']);
