<?php

namespace app\common;

use Monolog\Handler\AbstractProcessingHandler;
use Monolog\Logger;

// stdout/stderr 分流 handler：WARNING 及以上写 STDERR，其余写 STDOUT
// （容器 entrypoint tee 把 stdout→app.log、stderr→err.log 并做 copytruncate 轮转，见 docker-entrypoint.sh）
class NestSplitStreamHandler extends AbstractProcessingHandler
{
    protected function write(array $record): void
    {
        $stream = $record['level'] >= Logger::WARNING ? \STDERR : \STDOUT;
        fwrite($stream, (string) $record['formatted']);
    }
}
