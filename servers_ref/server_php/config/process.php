<?php

$disableCron = filter_var(getenv('DISABLE_CRON') ?: 'false', FILTER_VALIDATE_BOOLEAN);

// 常驻后台进程（无 listen = 纯进程，不监听端口）
$processes = [
    // worker 注册 + 心跳：把本 PHP 节点注册进 qadmin:workers，监控页与 Go/Rust/NestJS 一起显示
    'worker_registry' => [
        'handler' => app\process\WorkerRegistry::class,
        'count' => 1,
    ],
    // 诊断采样指令总线订阅：常驻订阅 qadmin:diag:profile:cmd，收指向本端指令时回包（请求-应答闭环）
    'diag_profile_subscriber' => [
        'handler' => app\process\DiagProfileSubscriber::class,
        'count' => 1,
    ],
    // 代理统计 CH flush：常驻排空本端 Redis buffer（手动健康检查/质量检查无条件写入），独立于 cron 开关
    // 不放进 !$disableCron 块——buffer 是 PHP 独有 key、他端不排空，本端必须无条件 flush（对齐 NestJS 独立 @Cron）
    'proxy_stats_flush' => [
        'handler' => app\process\ProxyStatsFlush::class,
        'count' => 1,
    ],
];

if (!$disableCron) {
    $processes['frontend_monitor'] = ['handler' => app\process\FrontendMonitor::class, 'count' => 1];
    // 定时任务调度器：每秒 tick，到点的 job 抢分布式锁执行，跨端恰好执行一次
    $processes['job_scheduler'] = [
        'handler' => app\process\JobScheduler::class,
        'count' => 1,
    ];
    // 资源采集：每 30 分钟抢锁采一条 redis 内存快照（qadmin:sys:mem_snapshot，跨端恰好一次）
    $processes['resource_collector'] = [
        'handler' => app\process\ResourceCollector::class,
        'count' => 1,
    ];
    // 代理健康检查：每 2 分钟抢 leader 锁全量探测（跨端共用 health_check_lock）+ 启动 Redis 镜像 seed
    $processes['proxy_health_cron'] = [
        'handler' => app\process\ProxyHealthCron::class,
        'count' => 1,
    ];
}

return $processes;
