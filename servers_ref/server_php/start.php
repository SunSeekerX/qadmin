#!/usr/bin/env php
<?php

use support\App;

ini_set('display_errors', 'on');
error_reporting(E_ALL);

if (version_compare(PHP_VERSION, '8.1', '<')) {
    exit("Require PHP >= 8.1\n");
}

require_once __DIR__ . '/vendor/autoload.php';

// App::run() 负责：加载 .env(若装了 vlucas/phpdotenv) → 加载 config → 按 config/server.php 起 HTTP worker → 按 config/process.php 起自定义进程
App::run();
