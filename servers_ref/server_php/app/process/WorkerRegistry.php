<?php

namespace app\process;

use Workerman\Worker;
use Workerman\Timer;
use support\Redis;
use app\common\Logger;
use app\common\RedisKeys;

// Worker 注册与指标上报：进程注册进 qadmin:workers，写心跳与指标快照
// 这是「PHP 作为 worker 与 Nest/Go/Rust/Python 共存」的核心。逐行对齐 servers_ref/server_py/app/infra/worker.py
// worker 标识用 HOSTNAME（对齐 Rust/Python，避免跨主机 PID 冲突），lang=php
class WorkerRegistry
{
    private string $workerId;
    private string $hostname;
    private int $pid;
    private string $startedAt;
    private int $startTs;

    // 趋势历史（进程内 L1，跨请求常驻）
    private array $memHistory = [];
    private array $elHistory = [];
    private array $poolHistory = [];
    private int $sampleCount = 0;
    private float $loopLagMs = 0.0;
    private float $lastSampleAt = 0.0;
    private ?array $cpuPrev = null; // [ticks, monotonic]

    const HEARTBEAT_INTERVAL = 10;
    const ZOMBIE_INTERVAL = 120;
    const SAMPLE_INTERVAL = 10;
    const SNAPSHOT_EVERY = 3;   // 每 3 次采样(30s)写一次快照
    const MAX_SAMPLES = 180;    // 30 分钟 x 每 10 秒

    public function onWorkerStart(Worker $worker): void
    {
        $this->hostname = getenv('HOSTNAME') ?: (getenv('COMPUTERNAME') ?: gethostname()) ?: 'unknown';
        $this->pid = getmypid();
        $this->workerId = "php_{$this->hostname}_{$this->pid}";
        $this->startTs = time();
        $this->startedAt = gmdate('Y-m-d\TH:i:s') . 'Z';
        $this->lastSampleAt = microtime(true);

        $this->safe(fn () => $this->register());
        $this->safe(fn () => $this->cleanupZombies());

        Timer::add(self::HEARTBEAT_INTERVAL, fn () => $this->safe(fn () => $this->heartbeat()));
        Timer::add(self::SAMPLE_INTERVAL, fn () => $this->safe(fn () => $this->sample()));
        Timer::add(self::ZOMBIE_INTERVAL, fn () => $this->safe(fn () => $this->cleanupZombies()));

        Logger::info('worker', "注册完成: {$this->workerId}");
    }

    public function onWorkerStop(Worker $worker): void
    {
        $this->safe(fn () => $this->deregister());
        Logger::info('worker', "注销完成: {$this->workerId}");
    }

    // 后台任务包裹：打印完整堆栈后吞掉，绝不让 timer 挂掉
    private function safe(callable $fn): void
    {
        try {
            $fn();
        } catch (\Throwable $e) {
            Logger::error('worker', "后台任务异常: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
    }

    // ========== 注册 / 注销 / 心跳 ==========

    private function register(): void
    {
        $info = ['lang' => 'php', 'pid' => $this->pid, 'hostname' => $this->hostname, 'startedAt' => $this->startedAt];
        Redis::hset(RedisKeys::WORKERS, $this->workerId, json_encode($info, JSON_UNESCAPED_UNICODE));
        Redis::set(RedisKeys::workerHeartbeat($this->workerId), '1', 'PX', RedisKeys::TTL_HEARTBEAT_MS);
    }

    private function deregister(): void
    {
        Redis::hdel(RedisKeys::WORKERS, $this->workerId);
        Redis::del(RedisKeys::workerHeartbeat($this->workerId));
        foreach (['trends', 'process', 'slots', 'runtime'] as $t) {
            Redis::del(RedisKeys::workerSnapshot($this->workerId, $t));
        }
    }

    private function heartbeat(): void
    {
        Redis::set(RedisKeys::workerHeartbeat($this->workerId), '1', 'PX', RedisKeys::TTL_HEARTBEAT_MS);
        $info = [
            'lang' => 'php',
            'pid' => $this->pid,
            'hostname' => $this->hostname,
            'startedAt' => $this->startedAt,
            'lastHeartbeat' => gmdate('Y-m-d\TH:i:s') . 'Z',
        ];
        Redis::hset(RedisKeys::WORKERS, $this->workerId, json_encode($info, JSON_UNESCAPED_UNICODE));
    }

    private function cleanupZombies(): void
    {
        $all = Redis::hgetall(RedisKeys::WORKERS) ?: [];
        foreach (array_keys($all) as $wid) {
            if ($wid === $this->workerId) {
                continue;
            }
            if (!Redis::exists(RedisKeys::workerHeartbeat($wid))) {
                Redis::hdel(RedisKeys::WORKERS, $wid);
                foreach (['trends', 'process', 'slots'] as $t) {
                    Redis::del(RedisKeys::workerSnapshot($wid, $t));
                }
            }
        }
    }

    // ========== 采样与快照 ==========

    private function sample(): void
    {
        // 事件循环延迟 = 实际间隔超出预期的毫秒数（对齐 Python overshoot-lag）
        $now = microtime(true);
        $this->loopLagMs = max(0.0, ($now - $this->lastSampleAt - self::SAMPLE_INTERVAL) * 1000.0);
        $this->lastSampleAt = $now;

        $nowMs = (int) round($now * 1000);
        $rss = $this->readRssBytes();
        $this->push($this->memHistory, ['timestamp' => $nowMs, 'rss' => $rss]);

        $el = ['timestamp' => $nowMs, 'mean' => $this->loopLagMs, 'p50' => $this->loopLagMs, 'p99' => $this->loopLagMs, 'max' => $this->loopLagMs];
        $this->push($this->elHistory, $el);

        $this->push($this->poolHistory, ['timestamp' => $nowMs, 'total' => 0, 'free' => 0, 'queued' => 0]);

        $this->sampleCount++;
        if ($this->sampleCount % self::SNAPSHOT_EVERY === 0) {
            $this->writeSnapshots($rss, $el);
        }
    }

    private function push(array &$ring, array $item): void
    {
        $ring[] = $item;
        if (count($ring) > self::MAX_SAMPLES) {
            array_shift($ring);
        }
    }

    private function writeSnapshots(int $rss, array $el): void
    {
        $trends = ['memory' => $this->memHistory, 'eventLoop' => $this->elHistory, 'mysqlPool' => $this->poolHistory];
        Redis::set(RedisKeys::workerSnapshot($this->workerId, 'trends'), json_encode($trends), 'EX', RedisKeys::TTL_SNAPSHOT_SEC);

        $vm = $this->readVmSizeBytes();
        $process = [
            'memory' => ['rss' => $rss, 'heapUsed' => $rss, 'heapTotal' => $vm, 'heapSizeLimit' => $vm, 'external' => 0, 'arrayBuffers' => 0],
            'cpu' => ['percent' => $this->readCpuPercent()],
            'uptime' => time() - $this->startTs,
            'handles' => $this->readFdCount(),
            'requests' => 0,
            'nativeContexts' => 0,
            'eventLoop' => ['mean' => $el['mean'], 'p50' => $el['p50'], 'p99' => $el['p99'], 'max' => $el['max']],
            'mysql' => ['total' => 0, 'free' => 0],
            'mysqlPools' => ['default' => ['total' => 0, 'free' => 0, 'queued' => 0, 'limit' => 0]],
            'mysqlServer' => new \stdClass(),
            'redis' => new \stdClass(),
            'gc' => ['majorCount' => 0, 'minorCount' => 0, 'lastPauseMs' => 0, 'maxPauseMs' => 0, 'totalPauseMs' => 0],
        ];
        Redis::set(RedisKeys::workerSnapshot($this->workerId, 'process'), json_encode($process), 'EX', RedisKeys::TTL_SNAPSHOT_SEC);
    }

    // ========== /proc 读取（Linux/WSL；非 Linux 回退 0）==========

    private function readRssBytes(): int
    {
        return $this->readProcStatusKb('VmRSS:') * 1024;
    }

    private function readVmSizeBytes(): int
    {
        return $this->readProcStatusKb('VmSize:') * 1024;
    }

    private function readProcStatusKb(string $prefix): int
    {
        $status = @file_get_contents('/proc/self/status');
        if ($status === false) {
            return 0;
        }
        foreach (explode("\n", $status) as $line) {
            if (str_starts_with($line, $prefix)) {
                return (int) preg_replace('/\D/', '', $line);
            }
        }
        return 0;
    }

    private function readFdCount(): int
    {
        $fds = @scandir('/proc/self/fd');
        return $fds === false ? 0 : max(0, count($fds) - 2);
    }

    // CPU 百分比：对齐 Rust/Python 口径（不除以核数）
    private function readCpuPercent(): float
    {
        $stat = @file_get_contents('/proc/self/stat');
        if ($stat === false) {
            return 0.0;
        }
        $fields = explode(' ', $stat);
        if (count($fields) < 15) {
            return 0.0;
        }
        $ticks = (float) $fields[13] + (float) $fields[14];
        $clk = 100.0; // SC_CLK_TCK 常见为 100
        $now = microtime(true);
        $percent = 0.0;
        if ($this->cpuPrev !== null) {
            [$prevTicks, $prevTime] = $this->cpuPrev;
            $elapsed = $now - $prevTime;
            if ($elapsed > 0) {
                $percent = max(0.0, $ticks - $prevTicks) / $clk / $elapsed * 100.0;
            }
        }
        $this->cpuPrev = [$ticks, $now];
        return round($percent, 2);
    }
}
