<?php

namespace app\biz\proxy_pool;

// 代理池纯函数核心：传输层配置合并 + 静态配置序列化 + URL 校验/脱敏，无 DB/Redis 依赖
// 对齐 NestJS proxy_pool_core.ts + proxy_pool_utils。本端不承载选路热路径(由 NestJS/Go 路由后端负责)，
// 仅维护配置/分组的 Redis 镜像与版本广播，故熔断器/滑动窗口/Alias Table 等运行态算法不在本端复刻
class ProxyPoolCore
{
    // 传输层默认值，逐字对齐 NestJS DEFAULT_TRANSPORT_CONFIG
    public const DEFAULT_TRANSPORT_CONFIG = [
        'tcpNoDelay' => true,
        'tcpKeepAlive' => true,
        'tcpKeepAliveInitialDelay' => 30000,
        'connections' => 240,
        'pipelining' => 1,
        'allowH2' => false,
        'keepAliveTimeout' => 90000,
        'keepAliveMaxTimeout' => 600000,
        'headersTimeout' => 120000,
        'bodyTimeout' => 600000,
        'socksTimeout' => 10000,
        'maxCachedSessions' => 100,
        'tlsFingerprintProfileId' => 0,
        'socksTlsVerify' => false,
    ];

    public const PROXY_STATUS_ENABLED = 1;
    public const PROXY_STATUS_DISABLED = 2;
    public const PROXY_STATUS_FAULT = 3;

    // 代理 URL 校验：socks4 已移除，保留 socks5 家族全集（对齐 NestJS createMany urlPattern）
    public static function isValidProxyUrl(string $url): bool
    {
        return (bool) preg_match('#^(https?|socks5\+tls|socks5h|socks5)://([^:@]+:[^:@]+@)?[^:/?#]+:\d+$#i', $url);
    }

    // 清洗 transportConfig：去 null/undefined 字段，空对象返回 null（不存库），对齐 sanitizeTransportConfig
    public static function sanitizeTransportConfig($tc): ?array
    {
        if (!is_array($tc)) {
            return null;
        }
        $cleaned = [];
        foreach ($tc as $k => $v) {
            if ($v !== null) {
                $cleaned[$k] = $v;
            }
        }
        return $cleaned ? $cleaned : null;
    }

    // 三级配置合并: 全局 <- 分组 <- 代理，null 字段跳过（对齐 resolveTransportConfig）
    public static function resolveTransportConfig(?array $global, ?array $group, ?array $proxy): array
    {
        $filterDefined = function (?array $obj): array {
            if (!$obj) {
                return [];
            }
            $out = [];
            foreach ($obj as $k => $v) {
                if ($v !== null) {
                    $out[$k] = $v;
                }
            }
            return $out;
        };
        return array_merge(self::DEFAULT_TRANSPORT_CONFIG, $filterDefined($global), $filterDefined($group), $filterDefined($proxy));
    }

    // 实体行(snake_case 对象) -> 静态配置数组（写 Redis configs hash 用）
    // JSON 字段顺序/键名逐字对齐 NestJS ProxyStaticConfig，保证路由后端反序列化一致
    public static function buildStaticConfig(object $row, array $groupIds): array
    {
        $config = [
            'id' => (int) $row->id,
            'tenantId' => (int) $row->tenant_id,
            'name' => $row->name,
            'url' => $row->url,
            'status' => (int) $row->status,
            'isHealthy' => ((int) $row->is_healthy) === 1,
            'baseWeight' => $row->base_weight !== null ? (int) $row->base_weight : 30,
            'tier' => $row->tier !== null ? (int) $row->tier : 3,
            'groupIds' => array_map('intval', $groupIds),
            'softConcurrencyLimit' => (int) ($row->soft_concurrency_limit ?? 0),
            'hardConcurrencyLimit' => (int) ($row->hard_concurrency_limit ?? 0),
            'fallbackMode' => $row->fallback_mode ?? 'none',
            'expiryWarnDays' => (int) ($row->expiry_warn_days ?? 0),
        ];
        $tc = self::decodeJson($row->transport_config ?? null);
        if ($tc) {
            $config['transportConfig'] = $tc;
        }
        if (!empty($row->expires_at)) {
            // epoch ms，DB 存 UTC datetime
            $config['expiresAtMs'] = strtotime($row->expires_at . ' UTC') * 1000;
        }
        if ($row->backup_proxy_id !== null) {
            $config['backupProxyId'] = (int) $row->backup_proxy_id;
        }
        return $config;
    }

    // 分组实体 -> Redis groups hash 值（对齐 NestJS groupCache 形状）
    public static function buildGroupCache(object $row): array
    {
        $cache = [
            'id' => (int) $row->id,
            'tenantId' => (int) $row->tenant_id,
            'name' => $row->name,
            'status' => (int) $row->status,
        ];
        $tc = self::decodeJson($row->transport_config ?? null);
        if ($tc) {
            $cache['transportConfig'] = $tc;
        }
        return $cache;
    }

    // 脱敏代理 URL（去凭据），对齐 maskProxyUrl
    public static function maskProxyUrl(string $url): string
    {
        $parts = parse_url($url);
        if ($parts === false || !isset($parts['host'])) {
            return $url;
        }
        $scheme = isset($parts['scheme']) ? $parts['scheme'] . '://' : '';
        $auth = '';
        if (isset($parts['user']) || isset($parts['pass'])) {
            $auth = '***:***@';
        }
        $port = isset($parts['port']) ? ':' . $parts['port'] : '';
        $path = $parts['path'] ?? '';
        return $scheme . $auth . $parts['host'] . $port . $path;
    }

    // 解析 JSON 列：已是数组直接返回，字符串则 decode，失败返回 null
    public static function decodeJson($v): ?array
    {
        if (is_array($v)) {
            return $v;
        }
        if (is_string($v) && $v !== '') {
            $decoded = json_decode($v, true);
            return is_array($decoded) ? $decoded : null;
        }
        return null;
    }

    // DB datetime -> ISO-8601 毫秒 + Z（对齐 JS Date.toJSON），与 nav/各模块 toIso 一致
    public static function toIso(?string $dt): ?string
    {
        if (!$dt) {
            return null;
        }
        $t = strtotime($dt . ' UTC');
        $ms = 0;
        if (str_contains($dt, '.')) {
            $frac = substr(strrchr($dt, '.'), 1);
            $ms = (int) substr(str_pad($frac, 3, '0'), 0, 3);
        }
        return gmdate('Y-m-d\TH:i:s', $t) . sprintf('.%03dZ', $ms);
    }

    // 错误分类（对齐 classifyProxyError，按异常消息归类，供压测/健康诊断用）
    public static function classifyError(string $msg): string
    {
        if (preg_match('/timeout|timed out|deadline/i', $msg)) {
            return 'timeout';
        }
        if (preg_match('/refused/i', $msg)) {
            return 'conn_refused';
        }
        if (preg_match('/socks/i', $msg)) {
            return 'socks_error';
        }
        if (preg_match('/ssl|tls|certificate|x509/i', $msg)) {
            return 'tls_error';
        }
        if (preg_match('/could not resolve|resolve host|no such host|getaddrinfo/i', $msg)) {
            return 'dns_error';
        }
        if (preg_match('/reset|broken pipe|eof/i', $msg)) {
            return 'conn_reset';
        }
        return 'other';
    }

    // 按状态码归类（对齐 classifyProxyErrorFromStatus）
    public static function classifyErrorFromStatus(?int $status): string
    {
        if ($status === null) {
            return 'connect';
        }
        if ($status === 429) {
            return '429';
        }
        if ($status >= 500) {
            return '5xx';
        }
        if ($status >= 400) {
            return '4xx';
        }
        return 'other';
    }
}
