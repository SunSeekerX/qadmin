<?php

return [
    'debug' => getenv('APP_ENV') !== 'production',
    'error_reporting' => E_ALL,
    // 进程时区恒 UTC（对齐 NestJS process.env.TZ='UTC'）：DB/进程恒 UTC，业务时区(BIZ_TIMEZONE)只用于显示和日界，经 Env::formatBizTime/bizDateRange 显式转换
    'default_timezone' => 'UTC',
    'request_class' => app\common\Request::class,
    'public_path' => base_path() . '/public',
    'runtime_path' => base_path() . '/runtime',
    // 用显式路由，不用控制器后缀自动路由
    'controller_suffix' => '',
    // 每请求新建控制器实例，避免常驻进程下的状态串用
    'controller_reuse' => false,
];
