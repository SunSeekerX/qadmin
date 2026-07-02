<?php

use Webman\Route;
use app\modules\system\role\RoleController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 路径与方法逐条对齐 NestJS RoleController。:roleId 通配放在 list/export/authUser 等字面路由之后避免遮蔽
Route::get('/system/role/list', [RoleController::class, 'list']);
Route::get('/system/role/authUser/allocatedList', [RoleController::class, 'allocatedList']);
Route::get('/system/role/authUser/unallocatedList', [RoleController::class, 'unallocatedList']);
Route::put('/system/role/authUser/cancel', [RoleController::class, 'cancel']);
Route::put('/system/role/authUser/cancelAll', [RoleController::class, 'cancelAll']);
Route::put('/system/role/authUser/selectAll', [RoleController::class, 'selectAll']);
Route::put('/system/role/dataScope', [RoleController::class, 'dataScope']);
Route::put('/system/role/changeStatus', [RoleController::class, 'changeStatus']);
Route::post('/system/role/export', [RoleController::class, 'export']);
Route::post('/system/role', [RoleController::class, 'add']);
Route::put('/system/role', [RoleController::class, 'update']);
Route::get('/system/role/{roleId:-?\d+}', [RoleController::class, 'one']);
Route::delete('/system/role/{roleIds}', [RoleController::class, 'delete']);
