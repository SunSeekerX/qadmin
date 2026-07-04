<?php

namespace app\common;

use support\Log;

// 统一日志助手：业务代码用 Logger::info('ctx', 'msg') 打日志，ctx 渲染进 NestLogFormatter 的 [ctx] 段
// （直接 echo 会绕过 formatter 丢失统一行格式；对齐 NestJS new Logger(ctx) / server_go logger.Named）
final class Logger
{
    public static function debug(string $ctx, string $message, array $context = []): void
    {
        Log::debug($message, ['ctx' => $ctx] + $context);
    }

    public static function info(string $ctx, string $message, array $context = []): void
    {
        Log::info($message, ['ctx' => $ctx] + $context);
    }

    public static function warning(string $ctx, string $message, array $context = []): void
    {
        Log::warning($message, ['ctx' => $ctx] + $context);
    }

    public static function error(string $ctx, string $message, array $context = []): void
    {
        Log::error($message, ['ctx' => $ctx] + $context);
    }
}
