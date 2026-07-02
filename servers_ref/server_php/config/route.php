<?php

use Webman\Route;
use support\Request;
use support\Response;
use app\modules\common\StaticController;

// 全局 API 前缀（对齐 /api-go /api-rust，本端 /api-php）
$prefix = getenv('API_GLOBAL_PREFIX') ?: '/api-php';

// 上传文件静态托管（对齐 NestJS /upload 前缀；Webman 默认仅托管 public_path，故显式路由服务 UPLOAD_PATH 共享卷）
// 在 /api-php 组外，公开访问（<img>/<a> 无法带 JWT）。{path:.+} 多段捕获 yyyy/MM/dd/uuid.ext
Route::get('/upload/{path:.+}', [StaticController::class, 'serve']);

Route::group($prefix, function () {
    // 健康检查（deploy.sh 探活打 {prefix}/）。闭包路由无 controller，AuthMiddleware 默认放行
    Route::get('', fn () => json(['code' => 200, 'msg' => 'qadmin_php ok']));

    // 各模块路由按 NestJS 结构挂载于此（随模块实现逐步补全）
    foreach (glob(app_path() . '/modules/*/routes.php') ?: [] as $file) {
        require $file;
    }
    foreach (glob(app_path() . '/modules/*/*/routes.php') ?: [] as $file) {
        require $file;
    }
    // 业务模块（biz/nav 等）
    foreach (glob(app_path() . '/biz/*/routes.php') ?: [] as $file) {
        require $file;
    }
});

// 未匹配任何路由 -> 信封 404（对齐 NestJS「Cannot {METHOD} {path}」，而非 Webman 默认 500）
Route::fallback(function (Request $request) {
    $body = ['code' => 404, 'msg' => 'Cannot ' . $request->method() . ' ' . $request->path()];
    return new Response(404, ['Content-Type' => 'application/json; charset=utf-8'], json_encode($body, JSON_UNESCAPED_UNICODE));
});

// 强制显式路由，禁用 /控制器/方法 自动路由
Route::disableDefaultRoute();
