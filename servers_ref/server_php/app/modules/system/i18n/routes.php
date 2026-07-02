<?php

use Webman\Route;
use app\modules\system\i18n\I18nController;

// 在 config/route.php 的全局前缀 group 内被 require，自动带 /api-php 前缀
// 对齐 NestJS @Controller('system/i18n')：langs / catalog/:lang / t，全部 GET 且公开
Route::get('/system/i18n/langs', [I18nController::class, 'langs']);
Route::get('/system/i18n/t', [I18nController::class, 'translate']);
Route::get('/system/i18n/catalog/{lang}', [I18nController::class, 'catalog']);
