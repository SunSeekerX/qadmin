<?php

return [
    'default' => [
        'handlers' => [
            [
                // stdout/stderr 分流（WARNING 及以上走 stderr）：容器 entrypoint tee 落盘 app.log/err.log 并轮转（50MB×5 gz）
                // 行格式统一 [PHP] PID  - YYYY/MM/DD HH:mm:ss  LEVEL [ctx] message（对齐 llysc/NestJS，见 NestLogFormatter）
                'class' => app\common\NestSplitStreamHandler::class,
                'constructor' => [Monolog\Logger::DEBUG],
                'formatter' => [
                    'class' => app\common\NestLogFormatter::class,
                    'constructor' => [],
                ],
            ],
        ],
    ],
];
