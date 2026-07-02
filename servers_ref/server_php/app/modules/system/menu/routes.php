<?php

use Webman\Route;
use app\modules\system\menu\MenuController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 字面/更具体路径先于 /{menuId} 注册，避免 list/treeselect 被数字参数路由吞掉
Route::get('/system/menu/list/exclude/{menuId:\d+}', [MenuController::class, 'outList']);
Route::get('/system/menu/list', [MenuController::class, 'list']);
Route::get('/system/menu/treeselect', [MenuController::class, 'treeselect']);
Route::get('/system/menu/roleMenuTreeselect/{roleId:\d+}', [MenuController::class, 'roleMenuTreeselect']);
Route::get('/system/menu/{menuId:-?\d+}', [MenuController::class, 'one']);
Route::post('/system/menu', [MenuController::class, 'add']);
Route::put('/system/menu', [MenuController::class, 'update']);
Route::delete('/system/menu/{menuId:\d+}', [MenuController::class, 'delete']);
