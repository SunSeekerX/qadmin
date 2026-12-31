<?php

namespace app\common;

use Webman\Bootstrap;
use Workerman\Worker;

// 集中读取环境变量 + 关键配置 fail-fast，对齐 NestJS common/env.ts
class Env implements Bootstrap
{
    // 每个 worker 进程启动时校验
    public static function start(?Worker $worker): void
    {
        // 进程时区恒 UTC（对齐 NestJS env.ts process.env.TZ='UTC'）：DB/进程恒 UTC，业务时区只用于显示和日界判定
        date_default_timezone_set('UTC');
        foreach (['DB_HOST', 'DB_USER', 'DB_DATABASE', 'REDIS_HOST'] as $key) {
            if (getenv($key) === false || getenv($key) === '') {
                throw new \RuntimeException("[env] 缺少必需配置: $key");
            }
        }
        // 生产环境 JWT_SECRET 必填
        if (self::isProd() && (getenv('JWT_SECRET') === false || getenv('JWT_SECRET') === '')) {
            throw new \RuntimeException('[env] 生产环境必须配置 JWT_SECRET');
        }
        // 启动 Banner（仅首个 worker 打印一次，对齐 llysc/Go/Rust 多行彩色格式）
        if ($worker !== null && $worker->id === 0) {
            self::printBanner();
        }
    }

    public static function appEnv(): string
    {
        return getenv('APP_ENV') ?: 'development';
    }

    public static function isDev(): bool
    {
        return self::appEnv() === 'development';
    }

    public static function isProd(): bool
    {
        return self::appEnv() === 'production';
    }

    public static function isDemo(): bool
    {
        return getenv('IS_DEMO_ENV') === 'true';
    }

    public static function apiGlobalPrefix(): string
    {
        return getenv('API_GLOBAL_PREFIX') ?: '/api-php';
    }

    public static function isOpenDoc(): bool
    {
        return getenv('IS_OPEN_DOC') === 'true';
    }

    // JWT 密钥：dev 兜底与 NestJS 完全一致（qadmin-dev-shared-jwt-secret），保证开发期跨端验签
    public static function jwtSecret(): string
    {
        $secret = getenv('JWT_SECRET');
        if ($secret !== false && $secret !== '') {
            return $secret;
        }
        return self::isDev() ? 'qadmin-dev-shared-jwt-secret' : '';
    }

    public static function sessionMaxSeconds(): int
    {
        $maximum = (int) getenv('ADMIN_SESSION_MAX_PERIOD');
        if ($maximum <= 0) {
            $maximum = (int) getenv('TOKEN_PERIOD');
        }
        return $maximum > 0 ? max(60, $maximum) : 30 * 86400;
    }

    public static function sessionIdleSeconds(): int
    {
        $idle = (int) getenv('ADMIN_SESSION_IDLE_PERIOD');
        return min($idle > 0 ? $idle : 7 * 86400, self::sessionMaxSeconds());
    }

    public static function fieldEncryptKey(): string
    {
        $key = getenv('FIELD_ENCRYPT_KEY');
        if ($key !== false && $key !== '') {
            return $key;
        }
        return self::isDev() ? 'qadmin-dev-field-key' : '';
    }

    public static function tenantEnable(): bool
    {
        return getenv('TENANT_ENABLE') !== 'false';
    }

    public static function uploadPath(): string
    {
        return getenv('UPLOAD_PATH') ?: (base_path() . '/../../server_data/shared/uploads');
    }

    // 业务时区（默认 Asia/Shanghai，通过 BIZ_TIMEZONE 环境变量可配置）
    public static function bizTimezone(): string
    {
        return getenv('BIZ_TIMEZONE') ?: 'Asia/Shanghai';
    }

    // 业务时区格式化
    public static function formatBizTime($timestamp = null): string
    {
        $ts = $timestamp === null ? time() : (is_int($timestamp) ? $timestamp : strtotime((string) $timestamp));
        return (new \DateTime('@' . $ts))->setTimezone(new \DateTimeZone(self::bizTimezone()))->format('Y-m-d H:i:s');
    }

    // 前端提交的业务时区时间串 → UTC datetime 串（统一转换入口，对齐 NestJS parseBizTime）
    // 含时区标记(Z/±hh:mm)的按其自身时区解析；裸串按业务时区解析；非法返回 null
    public static function bizToUtc($value): ?string
    {
        $s = $value === null ? '' : trim((string) $value);
        if ($s === '') return null;
        $hasTz = str_ends_with($s, 'Z') || preg_match('/[+-]\d{2}:?\d{2}$/', $s);
        try {
            $dt = $hasTz ? new \DateTime($s) : new \DateTime($s, new \DateTimeZone(self::bizTimezone()));
            return $dt->setTimezone(new \DateTimeZone('UTC'))->format('Y-m-d H:i:s');
        } catch (\Throwable $e) {
            return null;
        }
    }

    // AI 诊断公开通道开关（默认关）：开启后 /monitor/diag/* 持 X-Diag-Key 免登录访问，未开则全部 404
    public static function monDiagPublicEnabled(): bool
    {
        return getenv('MON_DIAG_PUBLIC_ENABLED') === 'true';
    }

    // ========== 业务时区「日期范围」→ UTC（对齐 NestJS env.ts bizDateRangeWhere/bizBeginToUtc/bizEndInclusiveToUtc）==========
    // DB 始终存 UTC，前端提交业务时区日期串。纯日期(len<=10)按整天算、datetime 精确；右闭区间；非法格式即跳过该端
    // 返回 [loUtc, hiUtc]，任一为 null 表示该端不加条件；调用方：if($lo)$q->where($col,'>=',$lo); if($hi)$q->where($col,'<=',$hi);
    public static function bizDateRange(?string $begin, ?string $end): array
    {
        return [self::bizBeginToUtc($begin), self::bizEndInclusiveToUtc($end)];
    }

    // 业务时区起点串 → UTC：纯日期→当天 00:00:00，datetime→原样；非法/空返回 null
    private static function bizBeginToUtc(?string $s): ?string
    {
        $s = $s === null ? '' : trim($s);
        if ($s === '') return null;
        try {
            $dt = new \DateTime($s, new \DateTimeZone(self::bizTimezone()));
            if (strlen($s) <= 10) $dt->setTime(0, 0, 0);
            return $dt->setTimezone(new \DateTimeZone('UTC'))->format('Y-m-d H:i:s');
        } catch (\Throwable $e) {
            return null;
        }
    }

    // 业务时区闭区间终点串 → UTC：纯日期→当天 23:59:59、datetime→原样，配 <= 右闭；DST 按 zone 算；非法/空返回 null
    private static function bizEndInclusiveToUtc(?string $s): ?string
    {
        $s = $s === null ? '' : trim($s);
        if ($s === '') return null;
        try {
            $dt = new \DateTime($s, new \DateTimeZone(self::bizTimezone()));
            if (strlen($s) <= 10) $dt->setTime(23, 59, 59);
            return $dt->setTimezone(new \DateTimeZone('UTC'))->format('Y-m-d H:i:s');
        } catch (\Throwable $e) {
            return null;
        }
    }

    // ========== ClickHouse（仅分析用，弱依赖，对齐 NestJS env.ts）==========

    // CH HTTP 接口地址，默认 http://localhost:8123
    public static function clickhouseUrl(): string
    {
        return getenv('CLICKHOUSE_URL') ?: 'http://localhost:8123';
    }

    public static function clickhouseUser(): string
    {
        return getenv('CLICKHOUSE_USER') ?: 'default';
    }

    public static function clickhousePassword(): string
    {
        return getenv('CLICKHOUSE_PASSWORD') ?: '';
    }

    // 当前库：dev=qadmin_dev / prod=qadmin
    public static function clickhouseDatabase(): string
    {
        return getenv('CLICKHOUSE_DATABASE') ?: 'qadmin_dev';
    }

    // clickhouse_ddl.sql 所在目录。servers_ref 下比根级后端多一层 ../，默认 ../../server_data/shared/clickhouse
    public static function clickhouseDdlDir(): string
    {
        return getenv('CLICKHOUSE_DDL_DIR') ?: (base_path() . '/../../server_data/shared/clickhouse');
    }

    // ========== i18n 国际化（对齐 NestJS env.ts）==========

    // 协商总开关：默认按 Accept-Language 协商；I18N_ENABLED=false 关闭协商固定用 i18nDefaultLang
    public static function i18nEnabled(): bool
    {
        return getenv('I18N_ENABLED') !== 'false';
    }

    // 强制锁定某语言（即使 enabled），优先级高于协商；空表示不强制
    public static function i18nForceLang(): string
    {
        return getenv('I18N_FORCE_LANG') ?: '';
    }

    // 默认/兜底语言，默认 zh-CN
    public static function i18nDefaultLang(): string
    {
        return getenv('I18N_DEFAULT_LANG') ?: 'zh-CN';
    }

    private static function printBanner(): void
    {
        $pid = getmypid();
        $appEnv = self::appEnv();
        $port = getenv('SERVER_PORT') ?: 9911;
        $prefix = self::apiGlobalPrefix();
        $localIp = self::getLocalIp();
        $bizTime = self::formatBizTime();

        echo "\n";
        echo "     \033[36m[PID {$pid}] App running at:\033[0m\n";
        echo "     - APP_ENV:  \033[32m{$appEnv}\033[0m\n";
        echo "     - Locale:   \033[32m" . date('Y-m-d H:i:s') . "\033[0m\n";
        echo "     - 业务时区: \033[33m{$bizTime}\033[0m\n";
        echo "     - Local:    \033[32mhttp://localhost:{$port}{$prefix}/\033[0m\n";
        echo "     - Network:  \033[32mhttp://{$localIp}:{$port}{$prefix}/\033[0m\n";
        echo "\n";
    }

    private static function getLocalIp(): string
    {
        $sock = @stream_socket_client('udp://8.8.8.8:80', $errno, $errstr, 1);
        if ($sock) {
            $name = stream_socket_get_name($sock, false);
            fclose($sock);
            if ($name !== false) {
                $ip = explode(':', $name)[0] ?? '';
                if ($ip !== '' && $ip !== '0.0.0.0') return $ip;
            }
        }
        $host = gethostname();
        $ip = $host ? gethostbyname($host) : '127.0.0.1';
        return $ip !== $host ? $ip : '127.0.0.1';
    }
}
