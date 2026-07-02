<?php

use Webman\Route;
use app\modules\monitor\diagnostics\DiagnosticsController;
use app\modules\monitor\diagnostics\DiagController;

// 在 config/route.php 的全局前缀 group 内被 require（modules/*/*/routes.php），自动带 /api-php 前缀
// 对齐 NestJS MonDiagnosticsController(管理端) + MonDiagController(公开) / server_py mon_diagnostics_router + mon_diag_router
// 均为字面路径无通配，注册顺序无歧义

// ===== 管理端（JWT + monitor:diagnostics:list + admin 角色）=====
Route::get('/monitor/diagnostics/cpu-profile', [DiagnosticsController::class, 'cpuProfile']);
Route::get('/monitor/diagnostics/workers', [DiagnosticsController::class, 'workers']);
Route::get('/monitor/diagnostics/realtime', [DiagnosticsController::class, 'realtime']);
Route::get('/monitor/diagnostics/report', [DiagnosticsController::class, 'report']);
Route::get('/monitor/diagnostics/diag-key', [DiagnosticsController::class, 'getDiagKey']);
Route::post('/monitor/diagnostics/diag-key/regenerate', [DiagnosticsController::class, 'regenerateDiagKey']);

// ===== 公开通道（X-Diag-Key 头鉴权，env 默认关→404）=====
Route::get('/monitor/diag/index', [DiagController::class, 'index']);
Route::get('/monitor/diag/report', [DiagController::class, 'report']);
Route::get('/monitor/diag/cpu-profile', [DiagController::class, 'cpuProfile']);
Route::get('/monitor/diag/realtime', [DiagController::class, 'realtime']);
