<?php

namespace app\common;

use Monolog\Formatter\NormalizerFormatter;
use Monolog\Logger;

// 统一日志行格式（对齐 llysc/NestJS 与 server_go nest_encoder.go / server_rust pretty_log.rs）：
// [PHP] PID  - YYYY/MM/DD HH:mm:ss  LEVEL [ctx] message {context json}
// 时间为业务时区墙钟（Env::bizTimezone）；INFO 映射 "  LOG"（5 字符右对齐）
// ctx 优先取 context['ctx']（app\common\Logger 助手传入），否则用 Monolog channel 名
class NestLogFormatter extends NormalizerFormatter
{
    private const LEVEL_LABELS = [
        Logger::DEBUG => 'DEBUG',
        Logger::INFO => '  LOG',
        Logger::NOTICE => '  LOG',
        Logger::WARNING => ' WARN',
        Logger::ERROR => 'ERROR',
        Logger::CRITICAL => 'FATAL',
        Logger::ALERT => 'FATAL',
        Logger::EMERGENCY => 'FATAL',
    ];

    public function format(array $record): string
    {
        $time = $record['datetime']->setTimezone(new \DateTimeZone(Env::bizTimezone()))->format('Y/m/d H:i:s');
        $level = self::LEVEL_LABELS[$record['level']] ?? str_pad($record['level_name'], 5, ' ', STR_PAD_LEFT);
        $context = $record['context'];
        $ctx = $context['ctx'] ?? $record['channel'];
        unset($context['ctx']);
        $line = sprintf('[PHP] %d  - %s  %s [%s] %s', getmypid(), $time, $level, $ctx, $record['message']);
        if (!empty($context)) {
            $line .= ' ' . $this->toJson($this->normalize($context), true);
        }
        if (!empty($record['extra'])) {
            $line .= ' ' . $this->toJson($this->normalize($record['extra']), true);
        }
        return $line . "\n";
    }
}
