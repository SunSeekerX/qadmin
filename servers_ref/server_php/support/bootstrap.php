<?php

// webman 2.x 进程/HTTP worker 启动引导入口：转 require framework 自带 bootstrap
// （加载 .env → Config → autoload.files → middleware → 执行 config/bootstrap.php 注册的 Bootstrap 类 → 路由）
require_once __DIR__ . '/../vendor/workerman/webman-framework/src/support/bootstrap.php';
