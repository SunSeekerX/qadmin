<?php

// 每个 worker 进程启动时执行。Env 做关键配置 fail-fast + 时区 + dev JWT 兜底
return [
    app\common\Env::class,
    app\common\DbKeepAlive::class,
];
