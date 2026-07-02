<?php

use Webman\Route;
use app\modules\system\config\ConfigController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 字面路径（list/configKey/refreshCache/export）先于 /:configId、/:configIds 注册，避免被参数吞掉
Route::get('/system/config/list', [ConfigController::class, 'list']);
Route::get('/system/config/configKey/{configKey}', [ConfigController::class, 'oneByConfigKey']);
Route::get('/system/config/{configId:\d+}', [ConfigController::class, 'one']);
Route::post('/system/config/export', [ConfigController::class, 'export']);
Route::post('/system/config', [ConfigController::class, 'add']);
Route::put('/system/config', [ConfigController::class, 'update']);
Route::delete('/system/config/refreshCache', [ConfigController::class, 'refreshCache']);
Route::delete('/system/config/{configIds}', [ConfigController::class, 'delete']);
