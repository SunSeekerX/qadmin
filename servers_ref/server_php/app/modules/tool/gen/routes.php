<?php

use Webman\Route;
use app\modules\tool\gen\GenController;

// 在 config/route.php 的全局前缀 group 内被 require（modules/*/*/routes.php glob 命中 tool/gen），自动带 /api-php 前缀
// 注册顺序敏感：静态/前缀段路由必须先于参数路由 /{tableId}，否则 list、db/list 会被 catch-all 吞掉
// 与 NestJS 装饰器声明顺序一致：list -> db/list -> preview -> genCode -> synchDb -> importTable -> {tableId} -> PUT -> DELETE
Route::get('/tool/gen/list', [GenController::class, 'list']);
Route::get('/tool/gen/db/list', [GenController::class, 'dbList']);
Route::get('/tool/gen/preview/{tableId:\d+}', [GenController::class, 'preview']);
Route::get('/tool/gen/genCode/{tableName}', [GenController::class, 'genCode']);
Route::get('/tool/gen/synchDb/{tableName}', [GenController::class, 'synchDb']);
Route::post('/tool/gen/importTable', [GenController::class, 'importTable']);
Route::put('/tool/gen', [GenController::class, 'update']);
Route::delete('/tool/gen/{tableIds:[\d,]+}', [GenController::class, 'delete']);
// catch-all 详情路由最后注册，{tableId:\d+} 约束避免吞掉上面的静态段
Route::get('/tool/gen/{tableId:\d+}', [GenController::class, 'getInfo']);
