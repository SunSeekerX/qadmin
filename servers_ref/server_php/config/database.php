<?php

// 三端共用同一 MySQL。禁止 ORM 关系映射，仅用查询构造器，表间关联由代码完成
return [
    'default' => 'mysql',
    'connections' => [
        'mysql' => [
            'driver' => 'mysql',
            'host' => getenv('DB_HOST') ?: '127.0.0.1',
            'port' => getenv('DB_PORT') ?: 3306,
            'database' => getenv('DB_DATABASE') ?: 'qadmin_dev',
            'username' => getenv('DB_USER') ?: 'root',
            'password' => getenv('DB_PASSWORD') ?: '',
            'unix_socket' => '',
            'charset' => 'utf8mb4',
            'collation' => 'utf8mb4_general_ci',
            'prefix' => '',
            'strict' => true,
            'engine' => null,
            // 服务器 UTC，业务北京时间：连接保持 UTC，时间在代码边界转换
            'timezone' => '+00:00',
        ],
    ],
];
