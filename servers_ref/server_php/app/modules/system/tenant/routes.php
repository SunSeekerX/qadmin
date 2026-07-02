<?php

use Webman\Route;
use app\modules\system\tenant\TenantController;
use app\modules\system\tenant\TenantPackageController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 注册顺序敏感：静态段路由（simple-list/get-id-by-website/get-id-by-name/register/list）
// 必须先于动态段 {id}/{ids}，且动态段加 \d+ / [\d,]+ 约束避免吞掉静态路径

// ---- 租户套餐（先于租户注册，路径无重叠但保持就近）----
Route::get('/system/tenant-package/enabled-list', [TenantPackageController::class, 'enabledList']);
Route::get('/system/tenant-package/list', [TenantPackageController::class, 'list']);
Route::get('/system/tenant-package/{id:\d+}', [TenantPackageController::class, 'one']);
Route::delete('/system/tenant-package/{ids:[\d,]+}', [TenantPackageController::class, 'delete']);
Route::post('/system/tenant-package', [TenantPackageController::class, 'add']);
Route::put('/system/tenant-package', [TenantPackageController::class, 'update']);

// ---- 租户 ----
Route::get('/system/tenant/simple-list', [TenantController::class, 'simpleList']);
Route::get('/system/tenant/get-id-by-website', [TenantController::class, 'getIdByWebsite']);
Route::get('/system/tenant/get-id-by-name', [TenantController::class, 'getIdByName']);
Route::post('/system/tenant/register', [TenantController::class, 'register']);
Route::get('/system/tenant/list', [TenantController::class, 'list']);
Route::get('/system/tenant/{id:-?\d+}', [TenantController::class, 'one']);
Route::delete('/system/tenant/{ids:[\d,]+}', [TenantController::class, 'delete']);
Route::post('/system/tenant', [TenantController::class, 'add']);
Route::put('/system/tenant', [TenantController::class, 'update']);
