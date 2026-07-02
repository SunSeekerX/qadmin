<?php

$port = getenv('SERVER_PORT') ?: 9911;
$count = getenv('WORKER_COUNT') ?: 4;

return [
    'listen' => 'http://0.0.0.0:' . $port,
    'transport' => 'tcp',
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
    'stdout_file' => runtime_path() . '/logs/stdout.log',
    'log_file' => runtime_path() . '/logs/workerman.log',
    'max_request' => 1000000,
];
