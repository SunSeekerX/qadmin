<?php

use Webman\Route;
use app\biz\proxy_pool\ProxyController;

// 在 config/route.php 全局前缀 group 内被 glob 加载（biz/*/routes.php），自动带 /api-php 前缀
// 路由顺序：固定/多段静态路由必须在 /{id} 参数路由之前注册，否则被参数路由捕获（对齐 NestJS 控制器排序）

// ========== 固定路径（必须在 :id 之前）==========
Route::get('/proxy/init', [ProxyController::class, 'init']);
Route::get('/proxy/route-stats', [ProxyController::class, 'routeStats']);
Route::get('/proxy/list', [ProxyController::class, 'list']);
Route::delete('/proxy/batch/{ids}', [ProxyController::class, 'deleteMany']);
Route::post('/proxy/health-check/all', [ProxyController::class, 'healthCheckAll']);

// 压测（固定路径）
Route::post('/proxy/stress-test', [ProxyController::class, 'stressTestStart']);
Route::get('/proxy/stress-test/stream/{taskId}', [ProxyController::class, 'stressTestStream']);
Route::post('/proxy/stress-test/stop/{taskId}', [ProxyController::class, 'stressTestStop']);
Route::get('/proxy/stress-test/tasks', [ProxyController::class, 'stressTestTasks']);
Route::get('/proxy/stress-test/targets', [ProxyController::class, 'stressTestTargets']);

// 配置
Route::get('/proxy/config/health-check', [ProxyController::class, 'getHealthCheckConfig']);
Route::put('/proxy/config/health-check', [ProxyController::class, 'updateHealthCheckConfig']);
Route::get('/proxy/config/transport', [ProxyController::class, 'getTransportConfig']);
Route::put('/proxy/config/transport', [ProxyController::class, 'updateTransportConfig']);

// 分组
Route::get('/proxy/group/list', [ProxyController::class, 'listGroups']);
Route::post('/proxy/group', [ProxyController::class, 'createGroup']);
Route::put('/proxy/group/{id}', [ProxyController::class, 'updateGroup']);
Route::delete('/proxy/group/{id}', [ProxyController::class, 'deleteGroup']);
Route::post('/proxy/groups/batch', [ProxyController::class, 'getProxiesGroups']);

// ClickHouse 统计
Route::get('/proxy/stats/dashboard', [ProxyController::class, 'getDashboard']);
Route::get('/proxy/stats/switch-logs', [ProxyController::class, 'getSwitchLogs']);

// TLS 指纹（/list 与 /test 先于 /{id}）
Route::get('/proxy/tls-profiles/list', [ProxyController::class, 'listTlsProfiles']);
Route::post('/proxy/tls-profiles/test', [ProxyController::class, 'testTlsProfile']);
Route::get('/proxy/tls-profiles/{id}', [ProxyController::class, 'getTlsProfile']);
Route::post('/proxy/tls-profiles', [ProxyController::class, 'createTlsProfile']);
Route::put('/proxy/tls-profiles/{id}', [ProxyController::class, 'updateTlsProfile']);
Route::delete('/proxy/tls-profiles/{id}', [ProxyController::class, 'deleteTlsProfile']);

// 批量检查 URL
Route::post('/proxy/batch-check', [ProxyController::class, 'batchCheck']);

// 批量创建（POST /proxy/batch 先于 POST /proxy）
Route::post('/proxy/batch', [ProxyController::class, 'createMany']);
Route::post('/proxy', [ProxyController::class, 'create']);

// ========== :id 参数路由（多段静态先于单段 {id}）==========
Route::get('/proxy/{id}/context-stats', [ProxyController::class, 'contextStats']);
Route::post('/proxy/{id}/health-check', [ProxyController::class, 'healthCheck']);
Route::post('/proxy/{id}/quality-check', [ProxyController::class, 'qualityCheck']);
Route::get('/proxy/{id}/health-history', [ProxyController::class, 'healthHistory']);
Route::delete('/proxy/{id}/health-history', [ProxyController::class, 'clearHealthHistory']);
Route::get('/proxy/{id}/groups', [ProxyController::class, 'getProxyGroups']);
Route::put('/proxy/{id}/groups', [ProxyController::class, 'setProxyGroups']);
Route::get('/proxy/{id}/latency-trend', [ProxyController::class, 'getLatencyTrend']);
Route::get('/proxy/{id}/context-history', [ProxyController::class, 'getContextHistory']);

Route::get('/proxy/{id}', [ProxyController::class, 'getById']);
Route::put('/proxy/{id}', [ProxyController::class, 'update']);
Route::delete('/proxy/{id}', [ProxyController::class, 'delete']);
