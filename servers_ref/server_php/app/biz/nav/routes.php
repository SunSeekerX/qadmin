<?php

use Webman\Route;
use app\biz\nav\NavController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 路由顺序：静态/多段具体路由必须在 {param} 之前注册，避免被参数路由捕获
// 注意：config/route.php 目前只 glob modules/*/routes.php 与 modules/*/*/routes.php，
//       需另加 biz/*/routes.php 的 glob 本文件才会被加载（见 gotchas）

// 公开：前端展示用导航数据（无需 JWT）
Route::get('/nav/data', [NavController::class, 'getNavData']);

// 分类
Route::get('/nav/categories', [NavController::class, 'getCategoriesPaging']);
Route::post('/nav/categories', [NavController::class, 'createCategory']);
Route::delete('/nav/categories', [NavController::class, 'bulkDeleteCategories']);

// 网站列表（静态多段路由先于 /categories/{id} 注册）
Route::get('/nav/categories/{categoryId}/websites/paging', [NavController::class, 'getWebsitesByCategoryPaging']);
Route::get('/nav/categories/{categoryId}/websites', [NavController::class, 'getWebsitesByCategory']);

Route::get('/nav/categories/{id}', [NavController::class, 'getCategoryById']);
Route::put('/nav/categories/{id}', [NavController::class, 'updateCategory']);
Route::delete('/nav/categories/{id}', [NavController::class, 'deleteCategory']);

// 网站
Route::get('/nav/websites', [NavController::class, 'getWebsites']);
Route::post('/nav/websites', [NavController::class, 'createWebsite']);
Route::delete('/nav/websites', [NavController::class, 'bulkDeleteWebsites']);
Route::get('/nav/websites/{id}', [NavController::class, 'getWebsiteById']);
Route::put('/nav/websites/{id}', [NavController::class, 'updateWebsite']);
Route::delete('/nav/websites/{id}', [NavController::class, 'deleteWebsite']);

// 静态路由 check-url / favicon 先于 {type}/{id}/sort 注册（深度不同，但显式排前更稳）
Route::get('/nav/check-url', [NavController::class, 'checkUrl']);
Route::get('/nav/favicon', [NavController::class, 'getFavicon']);

// 更新排序：{type} ∈ {categories, websites}
Route::put('/nav/{type}/{id}/sort', [NavController::class, 'updateSort']);
