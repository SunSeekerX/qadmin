<?php

namespace app\common;

// ClickHouse（统计/分析）不可用：查询失败/超时抛出。对齐 NestJS ClickHouseUnavailableException
// 由 ExceptionHandler 映射为真实 HTTP 503（body code 503），让监控/代理/缓存按状态码识别失败，
// 不伪装成 HTTP 200/空/0。CH 仅分析用、弱依赖，随时可丢
class ClickHouseUnavailableException extends \RuntimeException
{
    public function __construct(string $msg = '统计数据暂不可用，请稍后重试')
    {
        parent::__construct($msg);
    }
}
