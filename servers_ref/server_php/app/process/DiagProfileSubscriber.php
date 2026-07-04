<?php

namespace app\process;

use Workerman\Worker;
use support\Redis;
use app\common\Logger;
use app\common\RedisKeys;
use app\modules\monitor\diagnostics\DiagnosticsService;

// CPU 采样指令总线订阅进程（对齐 NestJS MonDiagProfileBusService.onModuleInit / server_py mon_diag_profile_bus.start）。
//
// 职责：常驻订阅 qadmin:diag:profile:cmd，收到 targets 含本 worker 的指令时本端采样并写回 result key，
// 形成请求-应答闭环（发起方轮询 result key 取回）。
//
// PHP 现实约束（重点）：
//   1) 本端 PHP-Workerman 同步 worker 不支持请求级 CPU 采样，写回的是结构化「不支持」结果（见 DiagnosticsService::runCpuProfile）。
//   2) 实际上各后端的可采语言集合(PROFILEABLE_LANGS)均不含 php，故没有后端会向本端 worker 发指令；
//      本进程主要保证协议完整：万一收到指向本端的指令，回包而非让发起方空等超时。
//   3) Pub/Sub 在 Workerman 下用 predis 阻塞式 pubSubLoop 实现：本进程为专用进程(无 listen、count=1)，阻塞可接受。
//      订阅连接独占一条 socket（用独立 Predis\Client），写回 result 用共享 Redis 门面（另一条连接），互不干扰。
class DiagProfileSubscriber
{
    private string $workerId;

    public function onWorkerStart(Worker $worker): void
    {
        $this->workerId = DiagnosticsService::selfWorkerId();
        Logger::info('diag', "采样指令总线订阅进程启动: {$this->workerId}");
        // 阻塞订阅循环：异常后退避重连，绝不让进程退出
        while (true) {
            try {
                $this->loop();
            } catch (\Throwable $e) {
                Logger::error('diag', "订阅循环异常，3 秒后重连: {$e->getMessage()}\n" . $e->getTraceAsString());
                sleep(3);
            }
        }
    }

    // 独立 Predis\Client 进入 pubSubLoop（subscribe 模式独占连接），收 message 即处理
    private function loop(): void
    {
        $client = new \Predis\Client([
            'scheme' => 'tcp',
            'host' => getenv('REDIS_HOST') ?: '127.0.0.1',
            'port' => (int) (getenv('REDIS_PORT') ?: 6379),
            'password' => getenv('REDIS_PASSWORD') ?: null,
            'database' => (int) (getenv('REDIS_DB') ?: 0),
        ]);
        $pubsub = $client->pubSubLoop();
        $pubsub->subscribe(RedisKeys::DIAG_PROFILE_CMD_CHANNEL);
        foreach ($pubsub as $message) {
            if ($message->kind === 'message') {
                $this->safeHandle((string) $message->payload);
            }
        }
    }

    // 单条指令处理包装：异常打全堆栈不冒泡到订阅循环
    private function safeHandle(string $payload): void
    {
        try {
            $this->handleCommand($payload);
        } catch (\Throwable $e) {
            Logger::error('diag', "指令处理异常: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
    }

    // 仅当 targets 含本 worker 才采样，采完写 result key（TTL 兜底防发起方掉线泄漏）。写回用共享门面连接
    private function handleCommand(string $payload): void
    {
        $cmd = json_decode($payload, true);
        if (!is_array($cmd) || !isset($cmd['targets']) || !is_array($cmd['targets']) || !in_array($this->workerId, $cmd['targets'], true)) {
            return;
        }
        $seconds = min(60, max(1, (int) ($cmd['seconds'] ?? 10)));
        $top = min(200, max(1, (int) ($cmd['top'] ?? 30)));
        $result = DiagnosticsService::runCpuProfile($seconds, $top, !empty($cmd['raw']));
        $key = RedisKeys::diagProfileResult((string) $cmd['requestId'], $this->workerId);
        try {
            Redis::set($key, json_encode($result, JSON_UNESCAPED_UNICODE), 'EX', RedisKeys::TTL_DIAG_PROFILE_RESULT);
        } catch (\Throwable $e) {
            Logger::error('diag', "采样结果写回失败: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
    }
}
