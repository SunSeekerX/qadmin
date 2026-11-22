<?php

$port = getenv('SERVER_PORT') ?: 9911;
$count = getenv('WORKER_COUNT') ?: 4;

return [
    // TCP transport preserves the explicit HTTP subclass (http:// would reset it in Workerman::listen).
    'listen' => 'tcp://0.0.0.0:' . $port,
    'transport' => 'tcp',
    'protocol' => app\modules\monitor\frontend\FrontendHttp::class,
    'context' => [],
    'name' => 'qadmin_php',
    'count' => (int) $count,
    'user' => '',
    'group' => '',
    'reusePort' => false,
    'event_loop' => '',
    'stop_timeout' => 5,
    // 传输层包体上限须覆盖 /common/uploads：最多 20 个文件，且每个文件业务上限 20MB（另有 multipart 开销）
    // 否则控制器声明“最多 20 个文件”但大文件批量上传会在传输层提前被拒
    'max_package_size' => 450 * 1024 * 1024,
    'pid_file' => runtime_path() . '/webman.pid',
    'status_file' => runtime_path() . '/webman.status',
    // Workerman 框架日志（stdout 重定向 + 运行时 lifecycle/错误日志）走进程 stdout/stderr，
    // 由容器 entrypoint tee 落盘 app.log/err.log 并轮转，与应用 Monolog(NestSplitStreamHandler) 同一管道；
    // 不再写 runtime/logs/*（未挂载、不轮转、游离于统一方案）。dev 本机跑仍照常输出到终端。
    'stdout_file' => '/dev/stdout',
    'log_file' => '/dev/stderr',
    'max_request' => 1000000,
];
