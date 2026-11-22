<?php

namespace app\biz\proxy_pool;

use support\Db;
use support\Redis;
use app\common\ApiException;
use app\common\DistributedLock;
use app\common\Env;
use app\common\Logger;
use app\common\RedisKeys;
use app\modules\system\tenant\TenantContext;

// 代理健康检查服务，对齐 NestJS proxy_health.service.ts
// 探测方式：curl 经 CURLOPT_PROXY 走代理 HEAD 探测目标 URL，测延迟/可达；HTTP 2xx-3xx 即健康
// 健康历史写 Redis List（<=50 条 7 天 TTL）。健康检查 cron 抢分布式 leader 锁，全集群只一个后端跑
//
// 注意：本端探测使用同步 curl（管理后台非热路径，单 worker 阻塞可接受），健康检查会更新 MySQL 的
// is_healthy/health_check_failures 并广播 config-changed，使路由后端感知健康状态变更
class ProxyHealthService
{
    private const HEALTH_CHECK_URL = 'https://www.google.com';
    private const TIMEOUT_SEC = 10;
    private const CONCURRENCY = 10; // PHP 同步模型无真并发，仅作分批日志参考；实际串行探测
    private const HEALTH_CONFIG_KEY = 'health_check';

    // ========== 配置 ==========

    public static function getConfig(): array
    {
        $row = ProxyTenant::table('biz_proxy_config')->where('config_key', self::HEALTH_CONFIG_KEY)->first(['config_json']);
        $json = $row ? (ProxyPoolCore::decodeJson($row->config_json) ?? []) : [];
        return ['cronEnabled' => ($json['cronEnabled'] ?? true) !== false];
    }

    // PUT /proxy/config/health-check
    public static function updateConfig(array $partial): array
    {
        $merged = self::getConfig();
        if (array_key_exists('cronEnabled', $partial)) {
            $merged['cronEnabled'] = (bool) $partial['cronEnabled'];
        }
        $now = gmdate('Y-m-d H:i:s');
        $json = json_encode($merged, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
        $row = ProxyTenant::table('biz_proxy_config')->where('config_key', self::HEALTH_CONFIG_KEY)->first(['id']);
        if ($row) {
            ProxyTenant::table('biz_proxy_config')->where('id', $row->id)->update(['config_json' => $json, 'update_time' => $now]);
        } else {
            ProxyTenant::table('biz_proxy_config')->insert([
                'tenant_id' => ProxyTenant::id(),
                'config_key' => self::HEALTH_CONFIG_KEY,
                'config_value' => '',
                'description' => '健康检查配置',
                'config_json' => $json,
                'create_time' => $now,
                'update_time' => $now,
                'create_by' => '',
                'update_by' => '',
                'remark' => '',
            ]);
        }
        ProxyPoolService::publishConfigChanged();
        return $merged;
    }

    // ========== 健康检查 ==========

    // POST /proxy/{id}/health-check
    public static function checkProxyById(int $proxyId): array
    {
        $proxy = ProxyTenant::requireOwned('biz_proxy', $proxyId);
        $result = self::checkProxy($proxy);
        self::onHealthChanged($proxyId, $result['healthy']);
        self::recordHealthCheck($proxyId, $result);
        return $result;
    }

    // POST /proxy/health-check/all：抢 leader 锁全量串行探测；抢不到返回 started=false
    public static function tryManualCheckAll(): bool
    {
        $token = DistributedLock::tryAcquire(RedisKeys::PROXY_HEALTH_CHECK_LOCK, self::estimateLockTtlMs());
        if ($token === null) {
            return false;
        }
        try {
            self::checkAllProxies();
            return true;
        } finally {
            DistributedLock::release(RedisKeys::PROXY_HEALTH_CHECK_LOCK, $token);
        }
    }

    // cron 入口（JobScheduler 调度）：开关关闭则跳过；抢 leader 锁后全量探测
    public static function cronCheckAllProxies(): void
    {
        TenantContext::runIgnore(fn () => self::runCronCheck());
    }

    private static function runCronCheck(): void
    {
        $token = DistributedLock::tryAcquire(RedisKeys::PROXY_HEALTH_CHECK_LOCK, self::estimateLockTtlMs());
        if ($token === null) {
            return;
        }
        try {
            self::checkAllProxies(true);
        } finally {
            DistributedLock::release(RedisKeys::PROXY_HEALTH_CHECK_LOCK, $token);
        }
    }

    private static function checkAllProxies(bool $cronOnly = false): void
    {
        $proxies = ProxyTenant::table('biz_proxy')->where('status', ProxyPoolCore::PROXY_STATUS_ENABLED)->get(['id', 'tenant_id', 'name', 'url'])->all();
        $disabled = [];
        if ($cronOnly) {
            $configs = ProxyTenant::table('biz_proxy_config')->where('config_key', self::HEALTH_CONFIG_KEY)->get(['tenant_id', 'config_json'])->all();
            foreach ($configs as $config) {
                if ((ProxyPoolCore::decodeJson($config->config_json)['cronEnabled'] ?? true) === false) {
                    $disabled[(int) $config->tenant_id] = true;
                }
            }
        }
        if (!$proxies) {
            return;
        }
        $healthy = 0;
        foreach ($proxies as $proxy) {
            $tenantId = TenantContext::isEnabled() ? (int) $proxy->tenant_id : 0;
            if (isset($disabled[$tenantId])) { continue; }
            $result = TenantContext::runWithTenant($tenantId, function () use ($proxy) {
                $result = self::checkProxy($proxy);
                self::onHealthChanged((int) $proxy->id, $result['healthy']);
                try {
                    self::recordHealthCheck((int) $proxy->id, $result);
                } catch (\Throwable $e) {
                    Logger::error('proxy', "记录健康检查历史失败: {$e->getMessage()}\n" . $e->getTraceAsString());
                }
                return $result;
            });
            if ($result['healthy']) {
                $healthy++;
            }
        }
        Logger::info('proxy', "健康检查完成: 健康 {$healthy}, 不健康 " . (count($proxies) - $healthy));
    }

    // 单代理探测：curl HEAD 经代理打 google，2xx-3xx 即健康
    private static function checkProxy(object $proxy): array
    {
        $start = microtime(true);
        $requestCtx = ['url' => self::HEALTH_CHECK_URL, 'method' => 'HEAD', 'proxy' => ProxyPoolCore::maskProxyUrl($proxy->url)];
        [$status, $errno, $errmsg] = self::curlThroughProxy($proxy->url, self::HEALTH_CHECK_URL, 'HEAD', self::TIMEOUT_SEC);
        $latencyMs = (int) ((microtime(true) - $start) * 1000);
        if ($errno !== 0) {
            return ['healthy' => false, 'latencyMs' => $latencyMs, 'error' => $errmsg, 'request' => $requestCtx];
        }
        $healthy = $status >= 200 && $status < 400;
        return ['healthy' => $healthy, 'latencyMs' => $latencyMs, 'statusCode' => $status, 'request' => $requestCtx];
    }

    // POST /proxy/batch-check：批量检查 URL（不需先创建代理）；最多 100 条
    public static function checkProxyUrls(array $urls): array
    {
        $results = [];
        foreach ($urls as $url) {
            $start = microtime(true);
            [$status, $errno, $errmsg] = self::curlThroughProxy((string) $url, self::HEALTH_CHECK_URL, 'HEAD', self::TIMEOUT_SEC);
            $latencyMs = (int) ((microtime(true) - $start) * 1000);
            if ($errno !== 0) {
                $results[] = ['url' => $url, 'healthy' => false, 'latencyMs' => $latencyMs, 'error' => $errmsg];
            } else {
                $results[] = ['url' => $url, 'healthy' => $status >= 200 && $status < 400, 'latencyMs' => $latencyMs];
            }
        }
        return $results;
    }

    // 健康状态变更回写 MySQL + 广播（对齐 onHealthChanged：失败累计 3 次才置不健康，恢复立即广播）
    private static function onHealthChanged(int $proxyId, bool $healthy): void
    {
        $row = ProxyTenant::table('biz_proxy')->where('id', $proxyId)->first(['id', 'is_healthy', 'health_check_failures']);
        if (!$row) {
            return;
        }
        $now = gmdate('Y-m-d H:i:s');
        if ($healthy) {
            $wasUnhealthy = ((int) $row->is_healthy) !== 1;
            ProxyTenant::table('biz_proxy')->where('id', $proxyId)->update([
                'is_healthy' => 1,
                'health_check_failures' => 0,
                'last_health_check' => $now,
                'update_time' => $now,
            ]);
            if ($wasUnhealthy) {
                ProxyPoolService::publishConfigChanged();
            }
            return;
        }
        // 不健康：失败计数 +1，达到 3 次且当前健康则置不健康并广播
        ProxyTenant::table('biz_proxy')->where('id', $proxyId)->update([
            'health_check_failures' => Db::raw('health_check_failures + 1'),
            'last_health_check' => $now,
            'update_time' => $now,
        ]);
        $failures = ((int) $row->health_check_failures) + 1;
        if ($failures >= 3 && ((int) $row->is_healthy) === 1) {
            ProxyTenant::table('biz_proxy')->where('id', $proxyId)->update(['is_healthy' => 0, 'update_time' => $now]);
            ProxyPoolService::publishConfigChanged();
        }
    }

    // ========== 健康检查历史（Redis List）==========

    public static function recordHealthCheck(int $proxyId, array $result): void
    {
        $key = RedisKeys::proxyHealthHistory($proxyId);
        $request = $result['request'] ?? null;
        $entry = json_encode([
            'time' => gmdate('Y-m-d\TH:i:s') . '.000Z',
            'healthy' => $result['healthy'],
            'latencyMs' => $result['latencyMs'],
            'statusCode' => $result['statusCode'] ?? null,
            'error' => $result['error'] ?? null,
            'request' => $request,
        ], JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
        Redis::lPush($key, $entry);
        Redis::lTrim($key, 0, RedisKeys::PROXY_HEALTH_HISTORY_MAX - 1);
        Redis::expire($key, RedisKeys::TTL_PROXY_HEALTH_HISTORY);

        // CH 请求级明细：健康探测结果即对代理自身的裁决（对齐 NestJS recordResult ctx='health_check'）
        // 不健康时按状态码归类，无状态码（连接层失败）按错误消息归类，供诊断
        $healthy = (bool) $result['healthy'];
        $errorType = null;
        if (!$healthy) {
            $errorType = isset($result['statusCode'])
                ? ProxyPoolCore::classifyErrorFromStatus((int) $result['statusCode'])
                : ProxyPoolCore::classifyError((string) ($result['error'] ?? ''));
        }
        ProxyStatsChService::recordRequestLog($proxyId, 'health_check', $healthy, (int) $result['latencyMs'], $errorType);
    }

    // GET /proxy/{id}/health-history
    public static function getHealthHistory(int $proxyId): array
    {
        ProxyTenant::requireOwned('biz_proxy', $proxyId);
        $list = Redis::lRange(RedisKeys::proxyHealthHistory($proxyId), 0, -1);
        $out = [];
        foreach ($list as $item) {
            $decoded = json_decode($item, true);
            if (is_array($decoded) && !empty($decoded['time'])) {
                $out[] = $decoded;
            }
        }
        return $out;
    }

    // DELETE /proxy/{id}/health-history
    public static function clearHealthHistory(int $proxyId): void
    {
        ProxyTenant::requireOwned('biz_proxy', $proxyId);
        Redis::del(RedisKeys::proxyHealthHistory($proxyId));
    }

    // ========== 质量检测 ==========

    // POST /proxy/{id}/quality-check：基础连通性(取出口IP) + 4 个上游可达性，算分评级（对齐 checkProxyQuality）
    public static function checkProxyQuality(int $proxyId): array
    {
        $proxy = ProxyTenant::requireOwned('biz_proxy', $proxyId);

        $items = [];
        $exitIp = '';
        $exitRegion = '';
        $baseLatencyMs = 0;

        // 1. 基础连通性：ip-api.com 取出口 IP，失败 fallback httpbin
        $baseItem = self::checkQualityTarget('base_connectivity', function () use ($proxy, &$exitIp, &$exitRegion, &$baseLatencyMs) {
            $start = microtime(true);
            [$status, $errno, , $body] = self::curlThroughProxy($proxy->url, 'http://ip-api.com/json/?fields=query,country,regionName', 'GET', 8, true);
            $latency = (int) ((microtime(true) - $start) * 1000);
            $data = $errno === 0 ? json_decode((string) $body, true) : null;
            if ($status === 200 && is_array($data) && !empty($data['query'])) {
                $exitIp = $data['query'];
                $exitRegion = implode(' / ', array_filter([$data['country'] ?? null, $data['regionName'] ?? null]));
                $baseLatencyMs = $latency;
                return ['status' => 'pass', 'httpStatus' => 200, 'latencyMs' => $latency, 'message' => "出口 IP: {$exitIp}"];
            }
            // fallback httpbin
            $start2 = microtime(true);
            [$status2, $errno2, , $body2] = self::curlThroughProxy($proxy->url, 'https://httpbin.org/ip', 'GET', 8, true);
            $latency2 = (int) ((microtime(true) - $start2) * 1000);
            $data2 = $errno2 === 0 ? json_decode((string) $body2, true) : null;
            if ($status2 === 200 && is_array($data2) && !empty($data2['origin'])) {
                $exitIp = $data2['origin'];
                $baseLatencyMs = $latency2;
                return ['status' => 'pass', 'httpStatus' => 200, 'latencyMs' => $latency2, 'message' => "出口 IP: {$exitIp} (httpbin)"];
            }
            return ['status' => 'fail', 'httpStatus' => $status2, 'latencyMs' => $latency2, 'message' => '无法获取出口 IP'];
        });
        $items[] = $baseItem;

        // 2-5. 上游可达性（串行，PHP 无并发）
        $upstreams = [
            ['openai', 'https://api.openai.com/v1/models', 'GET', [200, 401]],
            ['anthropic', 'https://api.anthropic.com/v1/messages', 'GET', [401, 405, 400]],
            ['gemini', 'https://generativelanguage.googleapis.com/$discovery/rest', 'GET', [200]],
            ['codex', 'https://codex.openai.com/v1/responses', 'POST', [401]],
        ];
        foreach ($upstreams as [$target, $url, $method, $allowed]) {
            $items[] = self::checkQualityTarget($target, function () use ($proxy, $url, $method, $allowed) {
                $start = microtime(true);
                [$status, $errno, $errmsg] = self::curlThroughProxy($proxy->url, $url, $method, self::TIMEOUT_SEC);
                if ($errno !== 0) {
                    throw new \RuntimeException($errmsg);
                }
                return self::judgeUpstream($status, (int) ((microtime(true) - $start) * 1000), $allowed);
            });
        }

        // 算分
        $score = 100;
        foreach ($items as $item) {
            if ($item['status'] === 'warn') {
                $score -= 10;
            }
            if ($item['status'] === 'fail') {
                $score -= 22;
            }
        }
        $score = max(0, $score);
        $grade = 'F';
        if ($score >= 90) {
            $grade = 'A';
        } elseif ($score >= 75) {
            $grade = 'B';
        } elseif ($score >= 60) {
            $grade = 'C';
        } elseif ($score >= 40) {
            $grade = 'D';
        }

        $pass = count(array_filter($items, fn ($i) => $i['status'] === 'pass'));
        $warn = count(array_filter($items, fn ($i) => $i['status'] === 'warn'));
        $fail = count(array_filter($items, fn ($i) => $i['status'] === 'fail'));

        // CH 请求级明细：质量检测同 health_check（探测即对代理自身裁决），只有 pass 算成功，warn/fail 算失败
        // ctx='quality_<target>'，失败按 _errorType（连接层）或状态码归类。对齐 NestJS recordResult 循环
        foreach ($items as $item) {
            $success = $item['status'] === 'pass';
            $errorType = $success ? null : ($item['_errorType'] ?? ProxyPoolCore::classifyErrorFromStatus($item['httpStatus'] ?? null));
            ProxyStatsChService::recordRequestLog($proxyId, 'quality_' . $item['target'], $success, (int) ($item['latencyMs'] ?? 0), $errorType);
        }

        // 移除内部字段 _errorType
        $items = array_map(function ($i) {
            unset($i['_errorType']);
            return $i;
        }, $items);

        return [
            'proxyId' => $proxyId,
            'score' => $score,
            'grade' => $grade,
            'summary' => "通过 {$pass} 项，告警 {$warn} 项，失败 {$fail} 项",
            'exitIp' => $exitIp,
            'exitRegion' => $exitRegion,
            'baseLatencyMs' => $baseLatencyMs,
            'checkedAt' => (int) (microtime(true) * 1000),
            'items' => $items,
        ];
    }

    private static function checkQualityTarget(string $target, callable $fn): array
    {
        $start = microtime(true);
        try {
            return array_merge(['target' => $target], $fn());
        } catch (\Throwable $e) {
            Logger::error('proxy', "质量检测项 {$target} 异常: {$e->getMessage()}\n" . $e->getTraceAsString());
            return [
                'target' => $target,
                'status' => 'fail',
                'latencyMs' => (int) ((microtime(true) - $start) * 1000),
                'message' => mb_substr($e->getMessage(), 0, 200),
                '_errorType' => ProxyPoolCore::classifyError($e->getMessage()),
            ];
        }
    }

    // 上游状态码判定（对齐 judgeUpstream）
    private static function judgeUpstream(int $httpStatus, int $latencyMs, array $allowed): array
    {
        if ($httpStatus === 403) {
            return ['status' => 'fail', 'httpStatus' => $httpStatus, 'latencyMs' => $latencyMs, 'message' => 'IP 被封禁'];
        }
        if ($httpStatus === 429) {
            return ['status' => 'warn', 'httpStatus' => $httpStatus, 'latencyMs' => $latencyMs, 'message' => '被限流 (429)'];
        }
        if (in_array($httpStatus, $allowed, true)) {
            $status = ($httpStatus >= 200 && $httpStatus < 300) ? 'pass' : 'warn';
            return ['status' => $status, 'httpStatus' => $httpStatus, 'latencyMs' => $latencyMs, 'message' => $status === 'pass' ? '正常' : "可达 ({$httpStatus})"];
        }
        return ['status' => 'fail', 'httpStatus' => $httpStatus, 'latencyMs' => $latencyMs, 'message' => "非预期状态码 {$httpStatus}"];
    }

    // ========== curl 经代理 ==========

    // 经代理发请求，返回 [httpStatus, errno, errmsg, body?]。socks5/socks5h/http(s) 用 CURLOPT_PROXY；socks5+tls 不支持(note)
    private static function curlThroughProxy(string $proxyUrl, string $targetUrl, string $method, int $timeoutSec, bool $withBody = false): array
    {
        $ch = curl_init();
        $opts = [
            CURLOPT_URL => $targetUrl,
            CURLOPT_RETURNTRANSFER => true,
            CURLOPT_FOLLOWLOCATION => false,
            CURLOPT_CONNECTTIMEOUT => min($timeoutSec, 10),
            CURLOPT_TIMEOUT => $timeoutSec,
            CURLOPT_SSL_VERIFYPEER => false,
            CURLOPT_SSL_VERIFYHOST => 0,
            CURLOPT_PROXY => self::curlProxyArg($proxyUrl),
        ];
        if ($method === 'HEAD') {
            $opts[CURLOPT_NOBODY] = true;
        } elseif ($method === 'POST') {
            $opts[CURLOPT_POST] = true;
            $opts[CURLOPT_POSTFIELDS] = '{}';
            $opts[CURLOPT_HTTPHEADER] = ['content-type: application/json'];
        } else {
            $opts[CURLOPT_CUSTOMREQUEST] = $method;
        }
        $proxyType = self::curlProxyType($proxyUrl);
        if ($proxyType !== null) {
            $opts[CURLOPT_PROXYTYPE] = $proxyType;
        }
        curl_setopt_array($ch, $opts);
        $body = curl_exec($ch);
        $status = (int) curl_getinfo($ch, CURLINFO_HTTP_CODE);
        $errno = curl_errno($ch);
        $errmsg = curl_error($ch);
        curl_close($ch);
        return [$status, $errno, $errmsg, $withBody ? ($body === false ? '' : $body) : null];
    }

    // 代理 URL -> curl PROXY 参数：socks5h 保留 host DNS 走代理；socks5+tls curl 不原生支持，降级 socks5
    private static function curlProxyArg(string $url): string
    {
        // curl 支持 socks5://、socks5h://、http://；socks5+tls 无对应类型，去掉 +tls 段降级为 socks5
        return str_replace('socks5+tls://', 'socks5h://', $url);
    }

    private static function curlProxyType(string $url): ?int
    {
        $scheme = strtolower((string) parse_url($url, PHP_URL_SCHEME));
        return match ($scheme) {
            'socks5' => CURLPROXY_SOCKS5,
            'socks5h', 'socks5+tls' => defined('CURLPROXY_SOCKS5_HOSTNAME') ? CURLPROXY_SOCKS5_HOSTNAME : CURLPROXY_SOCKS5,
            default => CURLPROXY_HTTP,
        };
    }

    // leader 锁 TTL：按代理数估算，最小 30s
    private static function estimateLockTtlMs(): int
    {
        $count = (int) ProxyTenant::table('biz_proxy')->where('status', ProxyPoolCore::PROXY_STATUS_ENABLED)->count();
        $estimated = (int) (ceil($count / self::CONCURRENCY) * self::TIMEOUT_SEC * 1000 + 10000);
        return max($estimated, 30000);
    }
}
