<?php

use Webman\Route;
use app\modules\system\dict\DictController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 注册顺序敏感：静态段路由必须先于 {typeId}/{dictCode} 等动态段，且动态段加正则约束避免吞掉静态路径
// 类型：list/optionselect/refreshCache/export -> {typeId:\d+} / {typeIds:[\d,]+}
// 数据：list/type/export -> {dictCode:\d+} / {dictDatas:[\d,]+}

// ---- 字典类型 ----
Route::get('/system/dict/type/list', [DictController::class, 'typeList']);
Route::get('/system/dict/type/optionselect', [DictController::class, 'optionselect']);
Route::delete('/system/dict/type/refreshCache', [DictController::class, 'refreshCache']);
Route::post('/system/dict/type/export', [DictController::class, 'exportType']);
Route::get('/system/dict/type/{typeId:\d+}', [DictController::class, 'oneType']);
Route::delete('/system/dict/type/{typeIds:[\d,]+}', [DictController::class, 'deleteType']);
Route::post('/system/dict/type', [DictController::class, 'addType']);
Route::put('/system/dict/type', [DictController::class, 'updateType']);

// ---- 字典数据 ----
Route::get('/system/dict/data/list', [DictController::class, 'dataList']);
Route::get('/system/dict/data/type/{dictType}', [DictController::class, 'dataByDictType']);
Route::post('/system/dict/data/export', [DictController::class, 'exportData']);
Route::get('/system/dict/data/{dictCode:\d+}', [DictController::class, 'oneData']);
Route::delete('/system/dict/data/{dictDatas:[\d,]+}', [DictController::class, 'deleteData']);
Route::post('/system/dict/data', [DictController::class, 'addData']);
Route::put('/system/dict/data', [DictController::class, 'updateData']);
