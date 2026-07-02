<?php

namespace app\modules\monitor\diagnostics;

use support\Redis;
use app\common\RedisKeys;
use app\modules\monitor\worker\WorkerService;

// CPU 采样跨 worker 指令总线（对齐 NestJS MonDiagProfileBusService / server_py mon_diag_profile_bus）。
//
// 两部分职责：
//   1) dispatch（HTTP worker 内，本类）：管理端 cpu-profile?worker= 来时，发布指令到 cmd channel，
//      轮询 result key 取回目标进程采样结果。
//   2) 订阅采样（常驻进程，见 app\process\DiagProfileSubscriber）：收指令、本端采样写回 result key。
//
// PHP 本端 lang=php 不在可采列表（DiagnosticsService::runCpuProfile 结构化降级），故：
//   - 订阅进程收到 targets 含本 worker 的指令时，写回的是「不支持采样」结构（保持请求-应答闭环，发起方不会超时空等）；
//   - dispatch 对 php 目标直接返回「暂不支持」，不发指令。
class DiagProfileBus
{
    // 支持真实 CPU 采样的语言（php 不在内，结构化降级）
    private const PROFILEABLE_LANGS = ['nestjs', 'go', 'rust'];

    // 在线 worker 列表（供采样目标选择，复用 WorkerService）
    public static function listWorkers(): array
    {
        return WorkerService::list();
    }

    // 派发采样：无 target 采本进程；target=all 广播全部可采 worker；指定单个则总线点对点
    public static function dispatch(?string $target, int $seconds, int $top, bool $raw): array
    {
        if (!$target) {
            return DiagnosticsService::runCpuProfile($seconds, $top, $raw);
        }

        $workers = WorkerService::list();

        if ($target === 'all') {
            $profileable = array_values(array_filter($workers, fn ($w) => in_array($w['lang'], self::PROFILEABLE_LANGS, true)));
            $requestId = self::selfWorkerId() . '_' . bin2hex(random_bytes(8));
            if ($profileable) {
                self::publishCommand($requestId, array_map(fn ($w) => $w['id'], $profileable), $seconds, $top, $raw);
            }
            $results = [];
            foreach ($workers as $worker) {
                if (in_array($worker['lang'], self::PROFILEABLE_LANGS, true)) {
                    $results[] = self::awaitResult($requestId, $worker['id'], $seconds);
                } else {
                    $results[] = ['workerId' => $worker['id'], 'lang' => $worker['lang'], 'error' => "{$worker['lang']} 暂不支持采样"];
                }
            }
            return ['results' => $results];
        }

        $targetWorker = null;
        foreach ($workers as $worker) {
            if ($worker['id'] === $target) {
                $targetWorker = $worker;
                break;
            }
        }
        if (!$targetWorker) {
            return ['workerId' => $target, 'error' => 'worker 不在线'];
        }
        if (!in_array($targetWorker['lang'], self::PROFILEABLE_LANGS, true)) {
            return ['workerId' => $target, 'lang' => $targetWorker['lang'], 'error' => "{$targetWorker['lang']} 暂不支持采样"];
        }
        $requestId = self::selfWorkerId() . '_' . bin2hex(random_bytes(8));
        self::publishCommand($requestId, [$target], $seconds, $top, $raw);
        return self::awaitResult($requestId, $target, $seconds);
    }

    // 发布采样指令（载荷字段与 NestJS/py/java 逐字一致）
    private static function publishCommand(string $requestId, array $targets, int $seconds, int $top, bool $raw): void
    {
        Redis::publish(RedisKeys::DIAG_PROFILE_CMD_CHANNEL, json_encode([
            'requestId' => $requestId,
            'targets' => $targets,
            'seconds' => $seconds,
            'top' => $top,
            'raw' => $raw,
            'wid' => self::selfWorkerId(),
        ], JSON_UNESCAPED_UNICODE));
    }

    // 轮询取回某 worker 的采样结果（取到即删；超时返回未响应）。HTTP worker 同步阻塞，sleep 轮询可接受
    private static function awaitResult(string $requestId, string $workerId, int $seconds): array
    {
        $key = RedisKeys::diagProfileResult($requestId, $workerId);
        $deadline = microtime(true) + $seconds + 10;
        while (microtime(true) < $deadline) {
            $json = Redis::get($key);
            if ($json) {
                Redis::del($key);
                $data = json_decode($json, true);
                return is_array($data) ? $data : ['workerId' => $workerId, 'error' => '采样结果解析失败'];
            }
            usleep(250000);
        }
        return ['workerId' => $workerId, 'error' => 'worker 未响应（可能离线、繁忙或不支持采样）'];
    }

    private static function selfWorkerId(): string
    {
        return DiagnosticsService::selfWorkerId();
    }
}
