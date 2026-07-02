<?php

use Webman\Route;
use app\modules\system\dept\DeptController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 字面路径先于 /:deptId 注册，避免被贪婪数字参数吞掉
Route::get('/system/dept/list', [DeptController::class, 'list']);
Route::get('/system/dept/treeselect', [DeptController::class, 'treeselect']);
Route::get('/system/dept/list/exclude/{deptId:\d+}', [DeptController::class, 'outList']);
Route::get('/system/dept/roleDeptTreeselect/{roleId:\d+}', [DeptController::class, 'roleDeptTreeselect']);
Route::get('/system/dept/{deptId:\d+}', [DeptController::class, 'one']);
Route::post('/system/dept', [DeptController::class, 'add']);
Route::put('/system/dept', [DeptController::class, 'update']);
Route::delete('/system/dept/{deptId:\d+}', [DeptController::class, 'delete']);
