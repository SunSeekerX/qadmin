<?php

use Webman\Route;
use app\modules\monitor\cache\CacheController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 路由对齐 Go server_go/internal/base/routes.go 的 monitor/cache 段
// 注意顺序：字面路径必须先于通配路径注册，避免被 {xxx:.+} 贪婪吞掉
// - getNames 先于 getValue/{cacheName}/{cacheKey:.+}
// - clearCacheAll 先于 clearCacheKey/{cacheKey:.+}
// cacheKey 用 {cacheKey:.+} 捕获整个尾段（可含 :，如 admin:user:token:1），Service 内再 ltrim '/'

Route::get('/monitor/cache', [CacheController::class, 'overview']);
Route::get('/monitor/cache/getNames', [CacheController::class, 'getNames']);
Route::get('/monitor/cache/getKeys/{cacheName}', [CacheController::class, 'getKeys']);
Route::get('/monitor/cache/getValue/{cacheName}/{cacheKey:.+}', [CacheController::class, 'getValue']);

Route::delete('/monitor/cache/clearCacheAll', [CacheController::class, 'clearCacheAll']);
Route::delete('/monitor/cache/clearCacheName/{cacheName}', [CacheController::class, 'clearCacheName']);
Route::delete('/monitor/cache/clearCacheKey/{cacheKey:.+}', [CacheController::class, 'clearCacheKey']);
