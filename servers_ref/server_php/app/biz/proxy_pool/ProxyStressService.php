<?php

namespace app\biz\proxy_pool;

use support\Redis;
use Workerman\Timer;
use app\common\ApiException;
use app\common\Logger;
use app\common\RedisKeys;
use app\modules\system\tenant\TenantContext;
use app\modules\system\i18n\BizErrors;

// 代理压测服务，对齐 NestJS proxy_stress.service.ts
//
// [并发能力说明] PHP-Workerman 单 worker 同步模型，无 Node/Go 的事件循环级真异步。本端用 curl_multi 实现
// 有限并发（同一 worker 内多句柄并行 select），并在 select 周期间隙推进度/查停止位。压测运行期间会阻塞
// 当前 worker（其余 worker 仍可服务 SSE 及其它请求，WORKER_COUNT 默认 4）。因此本端并发与吞吐弱于 Node/Go，
// 高并发档（>200）实际有效并发受 curl_multi + 单进程 CPU 限制，仅作功能近似。
//
// 任务编排：startTask 用 Workerman\Timer 一次性定时器后台跑（HTTP 立即返回 taskId+ticket），
//   进度快照写 Redis List（qadmin:proxy:stress:progress:{taskId}），SSE 端点轮询该 List 流式下发；
//   停止：SSE/stop 写停止标志位 qadmin:proxy:stress:stop:{taskId}，压测循环每个 select 周期检查
class ProxyStressService
{
    private const VALID_MODES = ['count', 'duration', 'step', 'bandwidth', 'explore', 'socks_diag'];
    private const VALID_METHODS = ['HEAD', 'GET', 'POST', 'PUT', 'DELETE', 'OPTIONS'];

    private const PRESET_TARGETS = [
        ['id' => 'google', 'label' => 'Google', 'url' => 'https://www.google.com', 'method' => 'HEAD'],
        ['id' => 'cloudflare', 'label' => 'Cloudflare', 'url' => 'https://1.1.1.1/cdn-cgi/trace', 'method' => 'GET'],
        ['id' => 'openai', 'label' => 'OpenAI API', 'url' => 'https://api.openai.com/v1/models', 'method' => 'GET'],
        ['id' => 'anthropic', 'label' => 'Anthropic API', 'url' => 'https://api.anthropic.com/v1/messages', 'method' => 'GET'],
        ['id' => 'gemini', 'label' => 'Gemini API', 'url' => 'https://generativelanguage.googleapis.com/$discovery/rest', 'method' => 'GET'],
        ['id' => 'httpbin', 'label' => 'HTTPBin', 'url' => 'https://httpbin.org/get', 'method' => 'GET'],
    ];

    // ========== 预设目标 ==========

    public static function getPresetTargets(): array
    {
        return self::PRESET_TARGETS;
    }

    // ========== 任务列表（本租户任务索引，仅 running）==========

    public static function listTasks(): array
    {
        $tasks = [];
        $tenantId = ProxyTenant::id();
        $indexKey = RedisKeys::proxyStressTenantTasks($tenantId);
        $taskIds = Redis::sMembers($indexKey);
        $stale = [];
        foreach (array_chunk($taskIds, 500) as $ids) {
            $rows = Redis::pipeline(function ($pipe) use ($ids) {
                foreach ($ids as $id) { $pipe->hGetAll(RedisKeys::proxyStressTask($id)); }
            });
            foreach ($ids as $i => $taskId) {
                $data = $rows[$i];
                if (($data['status'] ?? '') !== 'running' || (int) ($data['tenantId'] ?? 0) !== $tenantId) {
                    $stale[] = $taskId;
                    continue;
                }
                $tasks[] = [
                    'taskId' => $taskId,
                    'status' => $data['status'],
                    'createdAt' => (int) ($data['createdAt'] ?? 0),
                    'proxyId' => (int) ($data['proxyId'] ?? 0),
                    'mode' => $data['mode'] ?? '',
                ];
            }
        }
        if ($stale) { Redis::sRem($indexKey, ...$stale); }
        usort($tasks, fn ($a, $b) => $b['createdAt'] <=> $a['createdAt']);
        return $tasks;
    }

    // ========== 启动任务 ==========

    public static function startTask(array $req): array
    {
        self::validateAndClamp($req);
        $proxy = ProxyTenant::requireOwned('biz_proxy', $req['proxyId']);
        $tenantId = ProxyTenant::id();
        $indexKey = RedisKeys::proxyStressTenantTasks($tenantId);

        // 原子并发限制
        $active = Redis::incr(RedisKeys::PROXY_STRESS_ACTIVE_COUNT);
        if ($active > RedisKeys::PROXY_STRESS_MAX_CONCURRENT) {
            Redis::decr(RedisKeys::PROXY_STRESS_ACTIVE_COUNT);
            throw new ApiException('最多同时运行 ' . RedisKeys::PROXY_STRESS_MAX_CONCURRENT . ' 个压测任务', 500);
        }
        Redis::expire(RedisKeys::PROXY_STRESS_ACTIVE_COUNT, RedisKeys::TTL_PROXY_STRESS_ACTIVE);

        $taskId = bin2hex(random_bytes(16));
        $ticket = bin2hex(random_bytes(16));
        $taskKey = RedisKeys::proxyStressTask($taskId);
        Redis::hMSet($taskKey, [
            'status' => 'running',
            'ticket' => $ticket,
            'tenantId' => (string) $tenantId,
            'createdAt' => (string) (int) (microtime(true) * 1000),
            'proxyId' => (string) $req['proxyId'],
            'mode' => $req['mode'],
        ]);
        Redis::expire($taskKey, RedisKeys::TTL_PROXY_STRESS_TASK);
        Redis::sAdd($indexKey, $taskId);
        Redis::expire($indexKey, RedisKeys::TTL_PROXY_STRESS_TASK);
        Redis::del(RedisKeys::proxyStressProgress($taskId));
        Redis::del(RedisKeys::proxyStressStop($taskId));

        // 一次性定时器后台执行（HTTP 立即返回）
        Timer::add(0.01, function () use ($taskId, $proxy, $req, $tenantId) {
            TenantContext::runWithTenant($tenantId, function () use ($taskId, $proxy, $req) {
                try {
                    self::runStressTest($taskId, $proxy, $req);
                } catch (\Throwable $e) {
                    Logger::error('proxy-stress', "任务 {$taskId} 异常: {$e->getMessage()}\n" . $e->getTraceAsString());
                    self::finishTask($taskId, 'error', null, $e->getMessage());
                }
            });
        }, [], false);

        return ['taskId' => $taskId, 'ticket' => $ticket];
    }

    // POST /proxy/stress-test/stop/{taskId}：写停止标志位（幂等）
    public static function stopTask(string $taskId): ?string
    {
        $task = Redis::hGetAll(RedisKeys::proxyStressTask($taskId));
        if (!$task || (int) ($task['tenantId'] ?? 0) !== ProxyTenant::id()) {
            throw BizErrors::bizError('NOT_FOUND');
        }
        $status = $task['status'];
        if (!$status || $status !== 'running') {
            return null;
        }
        Redis::set(RedisKeys::proxyStressStop($taskId), '1', 'EX', RedisKeys::TTL_PROXY_STRESS_TASK);
        return null;
    }

    // ========== SSE（轮询 Redis 进度 List 流式下发）==========
    // 校验 ticket -> 返回 false 则控制器回 403/404。流式实现见控制器 streamSSE（用 Workerman 原始连接）
    public static function getTaskMeta(string $taskId): array
    {
        return Redis::hGetAll(RedisKeys::proxyStressTask($taskId));
    }

    // ========== 输入校验 + 上限 ==========

    private static function validateAndClamp(array &$req): void
    {
        $clamp = function ($val, $min, $def, $max) {
            $n = is_numeric($val) ? $val + 0 : $def;
            return min(max($n, $min), $max);
        };
        $req['proxyId'] = (int) ($req['proxyId'] ?? 0);
        if ($req['proxyId'] <= 0) {
            throw new ApiException('proxyId 必填', 400);
        }
        $req['targetUrl'] = (isset($req['targetUrl']) && is_string($req['targetUrl']) && $req['targetUrl'] !== '') ? $req['targetUrl'] : 'https://www.google.com';
        $method = isset($req['method']) && is_string($req['method']) ? strtoupper($req['method']) : '';
        $req['method'] = in_array($method, self::VALID_METHODS, true) ? $method : 'HEAD';
        $mode = isset($req['mode']) && is_string($req['mode']) ? $req['mode'] : '';
        if (!in_array($mode, self::VALID_MODES, true)) {
            throw new ApiException('无效的压测模式: ' . ($mode ?: '(空)') . '，可选: ' . implode(', ', self::VALID_MODES), 400);
        }
        $req['mode'] = $mode;

        $req['concurrency'] = (int) $clamp($req['concurrency'] ?? null, 1, 10, 500);
        $req['totalCount'] = (int) $clamp($req['totalCount'] ?? null, 1, 100, 100000);
        $req['durationSec'] = (int) $clamp($req['durationSec'] ?? null, 1, 10, 300);
        $req['timeoutSec'] = (int) $clamp($req['timeoutSec'] ?? null, 1, 15, 60);

        if ($mode === 'step') {
            $steps = $req['steps'] ?? [];
            if (!is_array($steps) || !$steps) {
                $steps = [10, 50, 100, 200];
            }
            $steps = array_slice($steps, 0, 10);
            $req['steps'] = array_map(fn ($s) => (int) $clamp($s, 1, 10, 1000), $steps);
            $req['stepSeconds'] = (int) $clamp($req['stepSeconds'] ?? null, 5, 10, 60);
        }
        if ($mode === 'bandwidth') {
            $req['bandwidthUrl'] = (isset($req['bandwidthUrl']) && is_string($req['bandwidthUrl']) && $req['bandwidthUrl'] !== '') ? $req['bandwidthUrl'] : 'https://speed.cloudflare.com/__down?bytes=10000000';
            $req['bandwidthSamples'] = (int) $clamp($req['bandwidthSamples'] ?? null, 1, 3, 20);
        }
        if ($mode === 'explore') {
            $req['errorThreshold'] = (float) $clamp($req['errorThreshold'] ?? null, 1, 15, 100);
            $req['latencyThreshold'] = (float) $clamp($req['latencyThreshold'] ?? null, 100, 5000, 30000);
            $req['stepSeconds'] = (int) $clamp($req['stepSeconds'] ?? null, 5, 10, 60);
        }
        if ($mode === 'socks_diag') {
            $req['socksSamples'] = (int) $clamp($req['socksSamples'] ?? null, 1, 5, 20);
            $req['keepAliveSec'] = (int) $clamp($req['keepAliveSec'] ?? null, 5, 30, 120);
        }
    }

    // ========== 核心压测 ==========

    private static function runStressTest(string $taskId, object $proxy, array $req): void
    {
        Logger::info('proxy-stress', "开始压测 代理={$proxy->name} mode={$req['mode']} concurrency={$req['concurrency']} target={$req['targetUrl']}");
        $result = match ($req['mode']) {
            'step' => self::runStepMode($taskId, $proxy, $req),
            'duration' => self::runDurationMode($taskId, $proxy, $req),
            'bandwidth' => self::runBandwidthMode($taskId, $proxy, $req),
            'explore' => self::runExploreMode($taskId, $proxy, $req),
            'socks_diag' => self::runSocksDiagMode($taskId, $proxy, $req),
            default => self::runCountMode($taskId, $proxy, $req),
        };

        $result['proxyId'] = (int) $proxy->id;
        $result['proxyName'] = $proxy->name;
        $result['proxyUrl'] = ProxyPoolCore::maskProxyUrl($proxy->url);
        $result['targetUrl'] = $req['targetUrl'];
        $result['mode'] = $req['mode'];

        $stopped = self::isStopped($taskId);
        self::finishTask($taskId, $stopped ? 'stopped' : 'done', $result, null);
        Logger::info('proxy-stress', "压测完成 代理={$proxy->name} total={$result['totalRequests']} success={$result['successCount']} fail={$result['failCount']}");
    }

    // 定量：跑 totalCount 次请求，curl_multi 维持 concurrency 个在飞
    private static function runCountMode(string $taskId, object $proxy, array $req): array
    {
        $collector = self::newCollector();
        $startMs = self::nowMs();
        self::runConcurrentCount($taskId, $proxy->url, $req, $collector, $req['totalCount'], $req['concurrency'], $startMs, $req['totalCount']);
        return self::buildResult($collector, self::nowMs() - $startMs, $req['concurrency']);
    }

    // 定时：跑 durationSec 秒
    private static function runDurationMode(string $taskId, object $proxy, array $req): array
    {
        $collector = self::newCollector();
        $startMs = self::nowMs();
        self::runConcurrentDuration($taskId, $proxy->url, $req, $collector, $req['durationSec'] * 1000, $req['concurrency'], $startMs);
        return self::buildResult($collector, self::nowMs() - $startMs, $req['concurrency']);
    }

    // 阶梯：每档并发跑 stepSeconds 秒
    private static function runStepMode(string $taskId, object $proxy, array $req): array
    {
        $allCollector = self::newCollector();
        $totalStartMs = self::nowMs();
        $stepResults = [];
        foreach ($req['steps'] as $concurrency) {
            if ($concurrency < 1 || self::isStopped($taskId)) {
                continue;
            }
            $stepCollector = self::newCollector();
            $stepStartMs = self::nowMs();
            self::runConcurrentDuration($taskId, $proxy->url, $req, $stepCollector, $req['stepSeconds'] * 1000, $concurrency, $stepStartMs);
            $stepRes = self::buildStepResult($stepCollector, self::nowMs() - $stepStartMs, $concurrency);
            $stepResults[] = $stepRes;
            self::mergeCollector($allCollector, $stepCollector);
            self::pushProgress($taskId, ['type' => 'step_complete', 'data' => $stepRes]);
        }
        $finalConcurrency = $stepResults ? end($stepResults)['concurrency'] : 0;
        $result = self::buildResult($allCollector, self::nowMs() - $totalStartMs, $finalConcurrency);
        $result['steps'] = $stepResults;
        return $result;
    }

    // 探索：并发翻倍直到错误率/延迟超阈值或超时
    private static function runExploreMode(string $taskId, object $proxy, array $req): array
    {
        $allCollector = self::newCollector();
        $totalStartMs = self::nowMs();
        $stepResults = [];
        $maxConcurrency = 0;
        $deadline = self::nowMs() + $req['durationSec'] * 1000;
        $concurrency = 5;
        while (!self::isStopped($taskId) && self::nowMs() < $deadline) {
            $remainMs = min($req['stepSeconds'] * 1000, $deadline - self::nowMs());
            if ($remainMs <= 0) {
                break;
            }
            $stepCollector = self::newCollector();
            $stepStartMs = self::nowMs();
            self::runConcurrentDuration($taskId, $proxy->url, $req, $stepCollector, $remainMs, $concurrency, $stepStartMs);
            $stepRes = self::buildStepResult($stepCollector, self::nowMs() - $stepStartMs, $concurrency);
            $stepResults[] = $stepRes;
            self::mergeCollector($allCollector, $stepCollector);
            self::pushProgress($taskId, ['type' => 'step_complete', 'data' => $stepRes]);
            if ($stepRes['errorRate'] > $req['errorThreshold'] || $stepRes['latencyP95'] > $req['latencyThreshold']) {
                break;
            }
            $maxConcurrency = $concurrency;
            $concurrency *= 2;
        }
        $finalConcurrency = $maxConcurrency ?: ($stepResults ? $stepResults[0]['concurrency'] : 0);
        $result = self::buildResult($allCollector, self::nowMs() - $totalStartMs, $finalConcurrency);
        $result['steps'] = $stepResults;
        $result['maxConcurrency'] = $maxConcurrency;
        return $result;
    }

    // 带宽：串行下载 bandwidthSamples 次大文件测速
    private static function runBandwidthMode(string $taskId, object $proxy, array $req): array
    {
        $timeoutMs = max($req['timeoutSec'] * 1000, 60000);
        $collector = self::newCollector();
        $speeds = [];
        $totalBytes = 0;
        $totalTimeMs = 0;
        $startMs = self::nowMs();
        for ($i = 0; $i < $req['bandwidthSamples'] && !self::isStopped($taskId); $i++) {
            [$bytes, $timeMs, $errno, $errmsg] = self::downloadFull($proxy->url, $req['bandwidthUrl'], (int) ($timeoutMs / 1000));
            if ($errno === 0 && $bytes > 0) {
                self::recordSuccess($collector, $timeMs);
                $totalBytes += $bytes;
                $totalTimeMs += $timeMs;
                if ($timeMs > 0) {
                    $speeds[] = ($bytes * 8) / ($timeMs / 1000) / 1000000;
                }
            } else {
                self::recordError($collector, ProxyPoolCore::classifyError($errmsg), $timeMs);
            }
            self::pushProgress($taskId, ['type' => 'progress', 'completed' => $i + 1, 'total' => $req['bandwidthSamples'], 'elapsedMs' => self::nowMs() - $startMs]);
        }
        $result = self::buildResult($collector, self::nowMs() - $startMs, 1);
        if ($speeds) {
            $avg = array_sum($speeds) / count($speeds);
            $variance = 0;
            foreach ($speeds as $sp) {
                $variance += ($sp - $avg) ** 2;
            }
            $result['bandwidth'] = [
                'downloadBytes' => $totalBytes,
                'downloadTimeMs' => $totalTimeMs,
                'speedBytesPerSec' => $totalTimeMs > 0 ? (int) round(($totalBytes * 1000) / $totalTimeMs) : 0,
                'speedMbps' => self::round2($avg),
                'samples' => count($speeds),
                'speedMinMbps' => self::round2(min($speeds)),
                'speedMaxMbps' => self::round2(max($speeds)),
                'speedAvgMbps' => self::round2($avg),
                'speedStdDevMbps' => self::round2(sqrt($variance / count($speeds))),
            ];
        }
        return $result;
    }

    // SOCKS 诊断（精简版）：仅 IP 轮转 + 隧道可达，握手拆分/DNS泄漏/长连接/复用本端不实现（note 标注）
    // [降级说明] NestJS 用裸 socket 逐阶段计时（TCP/SOCKS/TLS/首字节）+ DNS 泄漏 + keep-alive，依赖 Node net/tls/socks 库；
    //   PHP 经 curl 无法拆分 SOCKS 握手各阶段，故仅做基于 curl 的 IP 轮转与可达性近似，其余字段返回 null
    private static function runSocksDiagMode(string $taskId, object $proxy, array $req): array
    {
        $scheme = strtolower((string) parse_url($proxy->url, PHP_URL_SCHEME));
        if (!in_array($scheme, ['socks5', 'socks5h', 'socks5+tls'], true)) {
            throw new \RuntimeException("SOCKS 诊断仅支持 SOCKS5/SOCKS5h/SOCKS5+TLS 代理，当前协议: {$scheme}");
        }
        $startMs = self::nowMs();
        $result = self::buildResult(self::newCollector(), 0, 0);
        $result['mode'] = 'socks_diag';

        self::pushProgress($taskId, ['type' => 'progress', 'completed' => 1, 'total' => 2, 'elapsedMs' => self::nowMs() - $startMs, 'data' => ['phase' => 'IP 轮转检测']]);
        $ipDist = [];
        $samples = 0;
        for ($i = 0; $i < $req['socksSamples'] * 2 && !self::isStopped($taskId); $i++) {
            [$status, $errno, , $body] = self::curlBody($proxy->url, 'http://ip-api.com/json/?fields=query', 10);
            if ($errno === 0 && $status === 200) {
                $data = json_decode((string) $body, true);
                if (is_array($data) && !empty($data['query'])) {
                    $ipDist[$data['query']] = ($ipDist[$data['query']] ?? 0) + 1;
                    $samples++;
                }
            }
            usleep(200000);
        }
        $uniqueIps = array_keys($ipDist);

        self::pushProgress($taskId, ['type' => 'progress', 'completed' => 2, 'total' => 2, 'elapsedMs' => self::nowMs() - $startMs, 'data' => ['phase' => '隧道可达检测']]);
        [$tStatus, $tErrno] = self::curlBody($proxy->url, 'https://1.1.1.1/cdn-cgi/trace', 10);
        $tunnelReachable = $tErrno === 0 && $tStatus > 0;

        $result['durationMs'] = self::nowMs() - $startMs;
        $result['socksDiag'] = [
            'handshakeBreakdown' => null,
            'ipRotation' => ['uniqueIps' => $uniqueIps, 'ipCount' => count($uniqueIps), 'ipDist' => (object) $ipDist, 'samples' => $samples],
            'dnsLeak' => [
                'proxyScheme' => $scheme,
                'tunnelReachable' => $tunnelReachable,
                'proxyDnsWorks' => $tunnelReachable,
                'localResolverIp' => '',
                'explanation' => "PHP 端经 curl 诊断：协议 {$scheme}，隧道" . ($tunnelReachable ? '可达' : '不可达') . '。握手拆分/DNS 泄漏/长连接/复用诊断本端未实现（curl 无法拆分 SOCKS 各阶段）',
            ],
            'keepAlive' => null,
            'reuseTest' => null,
        ];
        return $result;
    }

    // ========== curl_multi 并发执行 ==========

    // 定量：完成 count 次（错误也计入完成），维持 concurrency 个在飞，周期推进度/查停止
    private static function runConcurrentCount(string $taskId, string $proxyUrl, array $req, array &$collector, int $count, int $concurrency, int $startMs, int $total): void
    {
        $multi = curl_multi_init();
        $launched = 0;
        $finished = 0;
        $handleMeta = [];
        $lastProgress = self::nowMs();

        $launch = function () use (&$multi, &$handleMeta, $proxyUrl, $req) {
            $ch = self::makeHandle($proxyUrl, $req['targetUrl'], $req['method'], $req['timeoutSec']);
            curl_multi_add_handle($multi, $ch);
            $handleMeta[(int) $ch] = ['start' => self::nowMs()];
        };

        for (; $launched < min($concurrency, $count); $launched++) {
            $launch();
        }

        do {
            curl_multi_exec($multi, $running);
            curl_multi_select($multi, 0.2);
            while ($info = curl_multi_info_read($multi)) {
                if ($info['msg'] !== CURLMSG_DONE) {
                    continue;
                }
                $ch = $info['handle'];
                self::collectHandle($collector, $ch, $handleMeta[(int) $ch]['start'] ?? self::nowMs());
                curl_multi_remove_handle($multi, $ch);
                curl_close($ch);
                unset($handleMeta[(int) $ch]);
                $finished++;
                if ($launched < $count && !self::isStopped($taskId)) {
                    $launch();
                    $launched++;
                }
            }
            if (self::nowMs() - $lastProgress >= 1000) {
                self::pushProgress($taskId, self::snapshot($collector, $startMs, $total, $concurrency));
                $lastProgress = self::nowMs();
                if (self::isStopped($taskId)) {
                    // 停止：不再补发新句柄，等在飞的结束
                    $count = $finished;
                }
            }
        } while ($finished < $launched && (!empty($handleMeta) || $running > 0));

        curl_multi_close($multi);
    }

    // 定时：deadline 前持续维持 concurrency 个在飞
    private static function runConcurrentDuration(string $taskId, string $proxyUrl, array $req, array &$collector, int $durationMs, int $concurrency, int $startMs): void
    {
        $multi = curl_multi_init();
        $handleMeta = [];
        $deadline = self::nowMs() + $durationMs;
        $lastProgress = self::nowMs();

        $launch = function () use (&$multi, &$handleMeta, $proxyUrl, $req) {
            $ch = self::makeHandle($proxyUrl, $req['targetUrl'], $req['method'], $req['timeoutSec']);
            curl_multi_add_handle($multi, $ch);
            $handleMeta[(int) $ch] = ['start' => self::nowMs()];
        };

        for ($i = 0; $i < $concurrency; $i++) {
            $launch();
        }

        do {
            curl_multi_exec($multi, $running);
            curl_multi_select($multi, 0.2);
            while ($info = curl_multi_info_read($multi)) {
                if ($info['msg'] !== CURLMSG_DONE) {
                    continue;
                }
                $ch = $info['handle'];
                self::collectHandle($collector, $ch, $handleMeta[(int) $ch]['start'] ?? self::nowMs());
                curl_multi_remove_handle($multi, $ch);
                curl_close($ch);
                unset($handleMeta[(int) $ch]);
                if (self::nowMs() < $deadline && !self::isStopped($taskId)) {
                    $launch();
                }
            }
            if (self::nowMs() - $lastProgress >= 1000) {
                self::pushProgress($taskId, self::snapshot($collector, $startMs, 0, $concurrency));
                $lastProgress = self::nowMs();
            }
        } while ((self::nowMs() < $deadline && !self::isStopped($taskId)) || !empty($handleMeta));

        curl_multi_close($multi);
    }

    // ========== curl 句柄 / 采集 ==========

    private static function makeHandle(string $proxyUrl, string $targetUrl, string $method, int $timeoutSec)
    {
        $ch = curl_init();
        $opts = [
            CURLOPT_URL => $targetUrl,
            CURLOPT_RETURNTRANSFER => true,
            CURLOPT_FOLLOWLOCATION => false,
            CURLOPT_CONNECTTIMEOUT => min($timeoutSec, 15),
            CURLOPT_TIMEOUT => $timeoutSec,
            CURLOPT_SSL_VERIFYPEER => false,
            CURLOPT_SSL_VERIFYHOST => 0,
            CURLOPT_PROXY => str_replace('socks5+tls://', 'socks5h://', $proxyUrl),
        ];
        $scheme = strtolower((string) parse_url($proxyUrl, PHP_URL_SCHEME));
        $opts[CURLOPT_PROXYTYPE] = match ($scheme) {
            'socks5' => CURLPROXY_SOCKS5,
            'socks5h', 'socks5+tls' => defined('CURLPROXY_SOCKS5_HOSTNAME') ? CURLPROXY_SOCKS5_HOSTNAME : CURLPROXY_SOCKS5,
            default => CURLPROXY_HTTP,
        };
        if ($method === 'HEAD') {
            $opts[CURLOPT_NOBODY] = true;
        } elseif ($method !== 'GET') {
            $opts[CURLOPT_CUSTOMREQUEST] = $method;
        }
        curl_setopt_array($ch, $opts);
        return $ch;
    }

    private static function collectHandle(array &$collector, $ch, int $startMs): void
    {
        $latency = self::nowMs() - $startMs;
        $errno = curl_errno($ch);
        $status = (int) curl_getinfo($ch, CURLINFO_HTTP_CODE);
        if ($errno !== 0) {
            self::recordError($collector, ProxyPoolCore::classifyError(curl_error($ch)), $latency);
            return;
        }
        if ($status >= 200 && $status < 400) {
            self::recordSuccess($collector, $latency);
        } else {
            self::recordError($collector, "http_{$status}", $latency);
        }
    }

    private static function downloadFull(string $proxyUrl, string $url, int $timeoutSec): array
    {
        $ch = self::makeHandle($proxyUrl, $url, 'GET', $timeoutSec);
        $start = self::nowMs();
        $body = curl_exec($ch);
        $timeMs = self::nowMs() - $start;
        $errno = curl_errno($ch);
        $errmsg = curl_error($ch);
        $bytes = $body === false ? 0 : strlen($body);
        curl_close($ch);
        return [$bytes, $timeMs, $errno, $errmsg];
    }

    private static function curlBody(string $proxyUrl, string $url, int $timeoutSec): array
    {
        $ch = self::makeHandle($proxyUrl, $url, 'GET', $timeoutSec);
        $body = curl_exec($ch);
        $status = (int) curl_getinfo($ch, CURLINFO_HTTP_CODE);
        $errno = curl_errno($ch);
        $errmsg = curl_error($ch);
        curl_close($ch);
        return [$status, $errno, $errmsg, $body === false ? '' : $body];
    }

    // ========== 延迟收集器（数组）==========

    private static function newCollector(): array
    {
        return ['latencies' => [], 'success' => 0, 'fail' => 0, 'errors' => []];
    }

    private static function recordSuccess(array &$c, int $latencyMs): void
    {
        $c['latencies'][] = $latencyMs;
        $c['success']++;
    }

    private static function recordError(array &$c, string $type, int $latencyMs): void
    {
        if ($latencyMs > 0) {
            $c['latencies'][] = $latencyMs;
        }
        $c['fail']++;
        $c['errors'][$type] = ($c['errors'][$type] ?? 0) + 1;
    }

    private static function mergeCollector(array &$a, array $b): void
    {
        $a['latencies'] = array_merge($a['latencies'], $b['latencies']);
        $a['success'] += $b['success'];
        $a['fail'] += $b['fail'];
        foreach ($b['errors'] as $k => $v) {
            $a['errors'][$k] = ($a['errors'][$k] ?? 0) + $v;
        }
    }

    private static function snapshot(array $c, int $startMs, int $total, int $concurrency): array
    {
        $completed = $c['success'] + $c['fail'];
        $elapsedSec = (self::nowMs() - $startMs) / 1000;
        $rps = $elapsedSec > 0 ? $completed / $elapsedSec : 0;
        $errorRate = $completed > 0 ? ($c['fail'] / $completed) * 100 : 0;
        $avg = 0;
        $p95 = 0;
        if ($c['latencies']) {
            $sorted = $c['latencies'];
            sort($sorted);
            $avg = (int) round(array_sum($sorted) / count($sorted));
            $p95 = $sorted[self::percentileIndex(count($sorted), 95)];
        }
        return [
            'type' => 'progress',
            'completed' => $completed,
            'total' => $total,
            'rps' => self::round2($rps),
            'errorRate' => self::round2($errorRate),
            'latencyAvg' => $avg,
            'latencyP95' => $p95,
            'concurrency' => $concurrency,
            'elapsedMs' => self::nowMs() - $startMs,
        ];
    }

    private static function buildResult(array $c, int $elapsedMs, int $concurrency): array
    {
        $total = $c['success'] + $c['fail'];
        $errorRate = $total > 0 ? ($c['fail'] / $total) * 100 : 0;
        $stats = self::latencyStats($c['latencies']);
        $rps = $elapsedMs > 0 ? ($total / $elapsedMs) * 1000 : 0;
        return [
            'proxyId' => 0, 'proxyName' => '', 'proxyUrl' => '', 'targetUrl' => '', 'mode' => '',
            'durationMs' => $elapsedMs, 'concurrency' => $concurrency,
            'totalRequests' => $total, 'successCount' => $c['success'], 'failCount' => $c['fail'],
            'errorRate' => self::round2($errorRate),
            'latencyMin' => $stats['min'], 'latencyAvg' => $stats['avg'], 'latencyP50' => $stats['p50'],
            'latencyP95' => $stats['p95'], 'latencyP99' => $stats['p99'], 'latencyMax' => $stats['max'],
            'latencyStdDev' => self::round2($stats['stdDev']),
            'rps' => self::round2($rps),
            'errorBreakdown' => (object) $c['errors'],
        ];
    }

    private static function buildStepResult(array $c, int $elapsedMs, int $concurrency): array
    {
        $total = $c['success'] + $c['fail'];
        $errorRate = $total > 0 ? ($c['fail'] / $total) * 100 : 0;
        $stats = self::latencyStats($c['latencies']);
        $rps = $elapsedMs > 0 ? ($total / $elapsedMs) * 1000 : 0;
        return [
            'concurrency' => $concurrency, 'durationMs' => $elapsedMs,
            'totalRequests' => $total, 'successCount' => $c['success'], 'failCount' => $c['fail'],
            'errorRate' => self::round2($errorRate),
            'latencyAvg' => $stats['avg'], 'latencyP50' => $stats['p50'], 'latencyP95' => $stats['p95'],
            'latencyP99' => $stats['p99'], 'latencyMax' => $stats['max'],
            'latencyStdDev' => self::round2($stats['stdDev']),
            'rps' => self::round2($rps),
            'errorBreakdown' => (object) $c['errors'],
        ];
    }

    private static function latencyStats(array $latencies): array
    {
        if (!$latencies) {
            return ['min' => 0, 'avg' => 0, 'p50' => 0, 'p95' => 0, 'p99' => 0, 'max' => 0, 'stdDev' => 0];
        }
        $sorted = $latencies;
        sort($sorted);
        $n = count($sorted);
        $avg = (int) round(array_sum($sorted) / $n);
        $variance = 0;
        foreach ($sorted as $v) {
            $variance += ($v - $avg) ** 2;
        }
        return [
            'min' => $sorted[0], 'avg' => $avg,
            'p50' => $sorted[self::percentileIndex($n, 50)],
            'p95' => $sorted[self::percentileIndex($n, 95)],
            'p99' => $sorted[self::percentileIndex($n, 99)],
            'max' => $sorted[$n - 1],
            'stdDev' => sqrt($variance / $n),
        ];
    }

    private static function percentileIndex(int $n, int $p): int
    {
        $idx = (int) floor(($n * $p) / 100) - 1;
        if ($idx < 0) {
            return 0;
        }
        if ($idx >= $n) {
            return $n - 1;
        }
        return $idx;
    }

    // ========== 任务状态 / 进度 ==========

    private static function pushProgress(string $taskId, array $snap): void
    {
        $key = RedisKeys::proxyStressProgress($taskId);
        Redis::rPush($key, json_encode($snap, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES));
        Redis::expire($key, RedisKeys::TTL_PROXY_STRESS_TASK);
        Redis::expire(RedisKeys::proxyStressTask($taskId), RedisKeys::TTL_PROXY_STRESS_TASK);
        Redis::expire(RedisKeys::proxyStressTenantTasks(ProxyTenant::id()), RedisKeys::TTL_PROXY_STRESS_TASK);
        Redis::expire(RedisKeys::PROXY_STRESS_ACTIVE_COUNT, RedisKeys::TTL_PROXY_STRESS_ACTIVE);
    }

    private static function finishTask(string $taskId, string $status, ?array $result, ?string $error): void
    {
        $taskKey = RedisKeys::proxyStressTask($taskId);
        $fields = ['status' => $status];
        if ($result !== null) {
            $fields['result'] = json_encode($result, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
        }
        if ($error !== null) {
            $fields['error'] = $error;
        }
        Redis::hMSet($taskKey, $fields);
        Redis::expire($taskKey, RedisKeys::TTL_PROXY_STRESS_TASK);
        // 终态进度入 List，供 SSE 收尾
        $terminal = ['type' => $status];
        $terminal['data'] = $result ?? ['error' => $error];
        self::pushProgress($taskId, $terminal);
        Redis::sRem(RedisKeys::proxyStressTenantTasks(ProxyTenant::id()), $taskId);
        Redis::decr(RedisKeys::PROXY_STRESS_ACTIVE_COUNT);
    }

    private static function isStopped(string $taskId): bool
    {
        return (bool) Redis::exists(RedisKeys::proxyStressStop($taskId));
    }

    private static function nowMs(): int
    {
        return (int) (microtime(true) * 1000);
    }

    private static function round2(float $n): float
    {
        return round($n * 100) / 100;
    }
}
