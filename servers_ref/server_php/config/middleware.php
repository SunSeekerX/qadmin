<?php

// 全局中间件，顺序即请求进入顺序（响应按逆序）。对齐 NestJS 守卫/拦截器链
return [
    '' => [
        app\modules\system\i18n\I18nMiddleware::class, // 语言解析（最外层，请求级上下文）
        app\middleware\AccessLogMiddleware::class,    // 请求耗时日志 + API 访问日志
        app\modules\monitor\frontend\FrontendMiddleware::class,
        app\middleware\ThrottleMiddleware::class,     // 全局限流 6000/60s（含登录在内的所有路由）
        app\middleware\AuthMiddleware::class,         // JWT 校验（读 #[PublicRoute] 跳过）
        app\middleware\TenantMiddleware::class,       // 租户上下文（紧跟 Auth；TENANT_ENABLE=false 时 no-op）
        app\middleware\PermissionMiddleware::class,   // 角色 + 权限校验（读 attributes）
        app\middleware\DemoEnvMiddleware::class,      // 演示环境拦截非 GET
        app\middleware\RepeatSubmitMiddleware::class, // 防重复提交
        app\middleware\DataScopeMiddleware::class,    // 数据权限 SQL 注入到 request
        app\middleware\OperationLogMiddleware::class, // 操作日志（执行后按结果落库）
    ],
];
