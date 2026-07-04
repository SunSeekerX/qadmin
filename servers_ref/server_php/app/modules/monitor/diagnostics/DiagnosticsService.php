<?php

namespace app\modules\monitor\diagnostics;

use support\Db;
use support\Redis;
use app\common\Env;
use app\common\ApiException;
use app\common\Logger;

// 系统底座级性能诊断（对齐 NestJS MonDiagnosticsService / server_py mon_diagnostics_service）：
// CPU 采样 / 实时实测指标 / AI 诊断报告 / 诊断 Key 管理。
//
// CPU 采样选择（重点，与他端不同）：本端走「结构化降级」不实采。
//   PHP-Workerman 的 HTTP worker 是同步阻塞模型：一个 worker 进程同一时刻只处理一个请求，
//   采样期间的 usleep 会把该 worker 阻塞为空闲，CPU-time profiler 拿不到样本、real-time profiler
//   只会采到 sleep 帧——都不能反映真实业务热点（不像 Node 事件循环 / Python asyncio 在采样窗口内
//   仍并发处理其他请求）。真正可用需在 worker 启动期常驻挂 excimer 全局采样 + 跨进程样本环，过重。
//   故 cpu-profile 返回对齐 NestJS 的结构（lang=php/totalSamples=0/hot=[]/note），HTTP 200 不报错；
//   note 说明限制并建议用 excimer。管理端仍可经总线采样其他可采后端（nestjs/go/rust/python），见 DiagProfileBus。
class DiagnosticsService
{
    // diag-key 的 sys_config 键名（跨后端契约逐字一致；本端 config 表无前缀）
    private const DIAG_KEY_CONFIG = 'mon_diag_api_key';

    // ========== CPU Profile（本端结构化降级，不实采）==========

    // 本进程采样：PHP-Workerman 同步 worker 不支持请求级 CPU 采样，返回对齐结构 + 说明
    public static function runCpuProfile(int $seconds, int $top, bool $includeRaw): array
    {
        $result = [
            'workerId' => self::selfWorkerId(),
            'lang' => 'php',
            'pid' => getmypid(),
            'seconds' => $seconds,
            'totalSamples' => 0,
            'totalMs' => 0,
            'special' => ['gcPct' => 0, 'idlePct' => 0, 'programPct' => 0],
            'hot' => [],
            'note' => 'PHP-Workerman 同步 worker 不支持请求级 CPU 采样（采样期 worker 阻塞为空闲，采不到真实热点）。'
                . '如需函数级热点，建议安装 excimer 扩展并在 worker 启动期常驻全局采样；'
                . '管理端可经诊断总线采样其他后端进程（nestjs/go/rust/python）。',
        ];
        if ($includeRaw) {
            $result['raw'] = [];
        }
        return $result;
    }

    // ========== 实时运行指标（1 秒窗口实测）==========

    // cpuPercent 用 getrusage(RUSAGE_SELF) 的 utime+stime 差分实测；内存用 /proc RSS（缺失回退 memory_get_usage）
    // 同步阻塞模型无事件循环，用 sleep overshoot 近似 eventLoopLagMs（对齐 server_py 字段口径）
    public static function getRealtimeStats(): array
    {
        $cpu0 = self::rusageCpuSeconds();
        $t0 = microtime(true);
        usleep(1000000);
        $elapsed = microtime(true) - $t0;
        $cpu1 = self::rusageCpuSeconds();

        $cpuPercent = $elapsed > 0 ? max(0.0, $cpu1 - $cpu0) / $elapsed * 100.0 : 0.0;
        $loopLagMs = max(0.0, ($elapsed - 1.0) * 1000.0);

        $rss = self::readRssBytes();
        $heap = memory_get_usage(true);
        return [
            'workerId' => self::selfWorkerId(),
            'lang' => 'php',
            'pid' => getmypid(),
            'uptimeSec' => self::uptimeSeconds(),
            // 进程真实 CPU 占用（单核 100% 为满）
            'cpuPercent' => round($cpuPercent * 10) / 10,
            // 无事件循环，用 sleep overshoot(ms) 近似主线程忙碌程度（对齐 server_py eventLoopLagMs）
            'eventLoopLagMs' => round($loopLagMs * 10) / 10,
            'memory' => ['rss' => $rss, 'heapUsed' => $heap, 'heapTotal' => $heap, 'external' => 0],
        ];
    }

    // ========== Redis 慢日志 ==========

    // SLOWLOG GET count（predis 走 executeRaw）。每项 [id, timestamp, durationUs, [args...], ...]
    public static function getRedisSlowLog(int $count): array
    {
        try {
            $raw = Redis::executeRaw(['SLOWLOG', 'GET', (string) $count]);
            if (!is_array($raw)) {
                return [];
            }
            $result = [];
            foreach ($raw as $entry) {
                if (!is_array($entry) || count($entry) < 4) {
                    continue;
                }
                $command = $entry[3];
                $result[] = [
                    'id' => $entry[0],
                    'timestamp' => $entry[1],
                    'durationUs' => $entry[2],
                    'command' => is_array($command) ? implode(' ', array_map('strval', $command)) : (string) $command,
                ];
            }
            return $result;
        } catch (\Throwable $e) {
            Logger::error('diagnostics', "Redis SLOWLOG 获取失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            return [];
        }
    }

    // ========== AI 诊断报告（一次拿全）==========

    // realtime + 进程指标 + 慢查询(本端无 SQL 收集器置空) + redis 慢日志（对齐 server_py get_ai_report）
    public static function getAiReport(): array
    {
        $realtime = self::getRealtimeStats();
        $rss = self::readRssBytes();
        $metrics = [
            'memoryRss' => $rss,
            'heapUsed' => $rss,
            'heapTotal' => $rss,
            'heapSys' => $rss,
            'numGoroutine' => 0,
            'numGC' => 0,
            'gcPauseTotal' => 0,
            'uptime' => self::uptimeSeconds(),
        ];
        return [
            'generatedAt' => gmdate('Y-m-d\TH:i:s') . sprintf('.%03dZ', (int) (explode('.', sprintf('%.3f', microtime(true)))[1] ?? 0)),
            'realtime' => $realtime,
            'metrics' => $metrics,
            // server_php 无慢 SQL 收集器（NestJS 专属），置空保持结构对齐
            'slowQueries' => [],
            'redisSlowLog' => self::getRedisSlowLog(20),
            'hint' => 'cpuPercent/eventLoopLagMs 异常时，用 cpu-profile?seconds=10 采样定位函数级热点（本端 PHP 不支持采样，可采其他后端）',
        ];
    }

    // ========== AI 诊断 Key（存 config 表）==========

    // 读 diag-key，无/空返回 null
    public static function getDiagKey(): ?string
    {
        $row = Db::table('sys_config')->where('config_key', self::DIAG_KEY_CONFIG)->first(['config_value']);
        $value = $row ? (string) $row->config_value : '';
        return $value !== '' ? $value : null;
    }

    // 生成/重置 diag-key（diag_ + 24 字节 hex）。已存在则更新，否则插入（对齐 NestJS regenerateDiagKey）
    public static function regenerateDiagKey(): string
    {
        $key = 'diag_' . bin2hex(random_bytes(24));
        $now = gmdate('Y-m-d H:i:s');
        $existing = Db::table('sys_config')->where('config_key', self::DIAG_KEY_CONFIG)->first(['config_id']);
        if ($existing) {
            Db::table('sys_config')->where('config_key', self::DIAG_KEY_CONFIG)->update([
                'config_value' => $key,
                'update_time' => $now,
            ]);
        } else {
            Db::table('sys_config')->insert([
                'config_name' => 'AI 诊断接口访问 Key',
                'config_key' => self::DIAG_KEY_CONFIG,
                'config_value' => $key,
                'config_type' => 'N',
                'remark' => '持有者可免登录访问 /monitor/diag/*',
                'create_by' => '',
                'update_by' => '',
                'create_time' => $now,
                'update_time' => $now,
            ]);
        }
        Logger::info('diagnostics', 'AI 诊断 Key 已' . ($existing ? '重置' : '生成'));
        return $key;
    }

    // 公开通道鉴权：env 关闭→404(对外不暴露端点存在)；key 缺失/不符→401（对齐 NestJS assertDiagKey）
    public static function assertDiagKey(?string $key): void
    {
        if (!Env::monDiagPublicEnabled()) {
            throw new ApiException('Not Found', 404);
        }
        $expected = self::getDiagKey();
        if (!$expected || !$key || !hash_equals($expected, $key)) {
            throw new ApiException('诊断 Key 无效或未配置', 401);
        }
    }

    // ========== 进程指标读取（/proc，与 ServerService 同口径）==========

    // 本 HTTP worker 的标识（与 WorkerRegistry 同构 php_{hostname}_{pid}，仅作来源标注）
    public static function selfWorkerId(): string
    {
        $hostname = getenv('HOSTNAME') ?: (getenv('COMPUTERNAME') ?: gethostname()) ?: 'unknown';
        return "php_{$hostname}_" . getmypid();
    }

    // 进程累计 CPU 秒（getrusage utime+stime）
    private static function rusageCpuSeconds(): float
    {
        $ru = getrusage();
        if (!is_array($ru)) {
            return 0.0;
        }
        $user = ($ru['ru_utime.tv_sec'] ?? 0) + ($ru['ru_utime.tv_usec'] ?? 0) / 1e6;
        $sys = ($ru['ru_stime.tv_sec'] ?? 0) + ($ru['ru_stime.tv_usec'] ?? 0) / 1e6;
        return (float) $user + (float) $sys;
    }

    // 进程 RSS 字节（/proc/self/status VmRSS；缺失回退 memory_get_usage(true)）
    private static function readRssBytes(): int
    {
        $status = @file_get_contents('/proc/self/status');
        if ($status !== false) {
            foreach (explode("\n", $status) as $line) {
                if (str_starts_with($line, 'VmRSS:')) {
                    return (int) preg_replace('/\D/', '', $line) * 1024;
                }
            }
        }
        return memory_get_usage(true);
    }

    // 进程运行秒数（/proc/self/stat starttime 与 /proc/uptime 差值；缺失回退 0，与 ServerService 同口径）
    private static function uptimeSeconds(): int
    {
        try {
            $statRaw = @file_get_contents('/proc/self/stat');
            $uptimeRaw = @file_get_contents('/proc/uptime');
            if ($statRaw === false || $uptimeRaw === false) {
                return 0;
            }
            $rparen = strrpos($statRaw, ')');
            $rest = $rparen === false ? $statRaw : substr($statRaw, $rparen + 1);
            $fields = preg_split('/\s+/', trim($rest));
            $startTicks = (float) ($fields[19] ?? 0);
            $clkTck = 100.0;
            $sysUptime = (float) explode(' ', trim($uptimeRaw))[0];
            $procUptime = $sysUptime - $startTicks / $clkTck;
            return $procUptime > 0 ? (int) $procUptime : 0;
        } catch (\Throwable $e) {
            Logger::error('diagnostics', "计算进程 uptime 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            return 0;
        }
    }
}
