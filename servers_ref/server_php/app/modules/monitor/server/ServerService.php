<?php

namespace app\modules\monitor\server;

use app\common\Logger;

// 服务器信息采集服务（对齐 NestJS mon_server.service / server_py mon_server_service）
// 纯只读采集：/proc（CPU/内存/负载）+ disk_free_space（磁盘）+ php_uname/gethostname（系统）+ PHP 进程信息
// 不引入新依赖。容器/WSL 内 /proc 可读；缺文件/取不到给合理默认并 echo 完整堆栈
//
// 字段口径逐字对齐 server_py（NestJS toFixed(2) -> number_format 2 位）：
//   cpu  {brand,cpuNum,physicalCores,used,sys,free}
//   mem  {total,used,free,usage}（GB 字符串）
//   sys  {computerName,osName,computerIp,osArch}
//   sysFiles [{dirName,sysTypeName,typeName,total,free,used,usage}]
//   node {version,uptime,cwd,numGoroutine,loadAvg}
class ServerService
{
    // 真实文件系统类型白名单（对齐 Go realFsTypes，排除 tmpfs/proc/sysfs 等伪文件系统）
    private const REAL_FS_TYPES = [
        'ext4', 'ext3', 'ext2', 'xfs', 'btrfs', 'ntfs', 'vfat', 'fat32',
        'apfs', 'hfs', 'hfsplus', 'zfs', 'ufs', 'jfs', 'reiserfs', 'f2fs', 'exfat', '9p',
    ];

    // ========== 聚合 ==========

    // 服务监控聚合 {cpu,mem,sys,sysFiles,node}（GET /monitor/server）
    public static function getServerInfo(): array
    {
        return [
            'cpu' => self::getCpu(),
            'mem' => self::getMem(),
            'sys' => self::getSys(),
            'sysFiles' => self::getSysFiles(),
            'node' => self::getNode(),
        ];
    }

    // ========== CPU ==========

    // CPU 信息（两次读 /proc/stat 间隔 200ms 算使用率；缺失给 0/Unknown）
    public static function getCpu(): array
    {
        [$used, $sys, $idle] = self::readCpuUsagePercent();
        $cpuNum = self::cpuCount();
        return [
            'brand' => self::readCpuBrand(),
            'cpuNum' => $cpuNum,
            'physicalCores' => $cpuNum,
            'used' => number_format($used, 2, '.', ''),
            'sys' => number_format($sys, 2, '.', ''),
            'free' => number_format($idle, 2, '.', ''),
        ];
    }

    // 逻辑核数（/proc/cpuinfo 计 processor 行；缺失回退 1）
    private static function cpuCount(): int
    {
        $count = 0;
        try {
            $raw = @file_get_contents('/proc/cpuinfo');
            if ($raw !== false) {
                $count = preg_match_all('/^processor\s*:/m', $raw);
            }
        } catch (\Throwable $e) {
            Logger::error('server', "读取 cpuinfo 核数失败: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
        return $count > 0 ? $count : 1;
    }

    // CPU 型号（/proc/cpuinfo model name；缺失 Unknown）
    private static function readCpuBrand(): string
    {
        try {
            $raw = @file_get_contents('/proc/cpuinfo');
            if ($raw !== false && preg_match('/^model name\s*:\s*(.+)$/m', $raw, $m)) {
                return trim($m[1]);
            }
        } catch (\Throwable $e) {
            Logger::error('server', "读取 cpu 型号失败: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
        return 'Unknown';
    }

    // 两次读 /proc/stat 算 CPU 使用率：返回 [user%, sys%, idle%]（含 200ms 间隔，对齐 Go/py）
    private static function readCpuUsagePercent(): array
    {
        [$u1, $s1, $i1, $t1] = self::readCpuStat();
        usleep(200000);
        [$u2, $s2, $i2, $t2] = self::readCpuStat();
        $dt = (float) ($t2 - $t1);
        if ($dt <= 0) {
            return [0.0, 0.0, 100.0];
        }
        return [
            ($u2 - $u1) / $dt * 100,
            ($s2 - $s1) / $dt * 100,
            ($i2 - $i1) / $dt * 100,
        ];
    }

    // 读 /proc/stat 首行 cpu 累计时间：返回 [user(含nice), sys, idle(含iowait), total]
    private static function readCpuStat(): array
    {
        try {
            $raw = @file_get_contents('/proc/stat');
            if ($raw === false) {
                return [0, 0, 0, 1];
            }
            $line = strtok($raw, "\n");
            $fields = preg_split('/\s+/', trim($line));
            if (count($fields) < 5 || $fields[0] !== 'cpu') {
                return [0, 0, 0, 1];
            }
            $vals = array_map('intval', array_slice($fields, 1));
            $total = array_sum($vals);
            $user = $vals[0] + $vals[1];
            $sys = $vals[2];
            $idle = $vals[3] + ($vals[4] ?? 0);
            return [$user, $sys, $idle, $total];
        } catch (\Throwable $e) {
            Logger::error('server', "读取 /proc/stat 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            return [0, 0, 0, 1];
        }
    }

    // ========== 内存 ==========

    // 系统内存（/proc/meminfo，used = total - available；GB 字符串，对齐 py get_mem）
    public static function getMem(): array
    {
        [$total, $free, $available] = self::readProcMeminfo();
        $used = $total - $available;
        $usage = $total > 0 ? ($used / $total * 100) : 0.0;
        return [
            'total' => self::toGb($total),
            'used' => self::toGb($used),
            'free' => self::toGb($free),
            'usage' => number_format($usage, 2, '.', ''),
        ];
    }

    // /proc/meminfo（kB -> bytes）：返回 [total, free, available]
    private static function readProcMeminfo(): array
    {
        $total = $free = $available = 0;
        try {
            $raw = @file_get_contents('/proc/meminfo');
            if ($raw !== false) {
                foreach (explode("\n", $raw) as $line) {
                    $fields = preg_split('/\s+/', trim($line));
                    if (count($fields) < 2) {
                        continue;
                    }
                    $val = (int) $fields[1] * 1024;
                    if ($fields[0] === 'MemTotal:') {
                        $total = $val;
                    } elseif ($fields[0] === 'MemFree:') {
                        $free = $val;
                    } elseif ($fields[0] === 'MemAvailable:') {
                        $available = $val;
                    }
                }
            }
        } catch (\Throwable $e) {
            Logger::error('server', "读取 /proc/meminfo 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
        return [$total, $free, $available];
    }

    // ========== 系统 ==========

    // 系统信息（主机名/OS/IP/架构，对齐 py get_sys）
    public static function getSys(): array
    {
        return [
            'computerName' => self::hostname(),
            'osName' => strtolower(php_uname('s')),
            'computerIp' => self::getLocalIp(),
            'osArch' => php_uname('m'),
        ];
    }

    // 主机名（gethostname 失败回退 php_uname('n')）
    private static function hostname(): string
    {
        $name = gethostname();
        return $name !== false && $name !== '' ? $name : php_uname('n');
    }

    // 本机对外 IP（UDP connect 8.8.8.8 让内核选出口网卡，不真发包；跳过 loopback/link-local）
    private static function getLocalIp(): string
    {
        try {
            $sock = @stream_socket_client('udp://8.8.8.8:80', $errno, $errstr, 1);
            if ($sock) {
                $name = stream_socket_get_name($sock, false);
                fclose($sock);
                if ($name) {
                    // name 形如 ip:port，rsplit 取 ip（IPv4）
                    $ip = substr($name, 0, strrpos($name, ':'));
                    if ($ip !== '' && !str_starts_with($ip, '127.') && !str_starts_with($ip, '169.254.')) {
                        return $ip;
                    }
                }
            }
        } catch (\Throwable $e) {
            Logger::error('server', "探测本机 IP 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
        }
        $byHost = gethostbyname(self::hostname());
        return $byHost !== self::hostname() && $byHost !== '' ? $byHost : '127.0.0.1';
    }

    // ========== 磁盘 ==========

    // 磁盘列表（扫 /proc/mounts 过滤真实文件系统，按设备聚合取最浅挂载点，disk_*_space 取容量）
    public static function getSysFiles(): array
    {
        $best = [];   // device -> {mountPoint,fsType}
        try {
            $raw = @file_get_contents('/proc/mounts');
            $lines = $raw === false ? [] : explode("\n", $raw);
        } catch (\Throwable $e) {
            Logger::error('server', "读取 /proc/mounts 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            $lines = [];
        }

        foreach ($lines as $line) {
            $fields = preg_split('/\s+/', trim($line));
            if (count($fields) < 3) {
                continue;
            }
            $device = self::unescapeMountField($fields[0]);
            $mountPoint = self::unescapeMountField($fields[1]);
            $fsType = $fields[2];
            if (!in_array(strtolower($fsType), self::REAL_FS_TYPES, true)) {
                continue;
            }
            // 单文件 bind mount（挂载点是文件而非目录）不是真实磁盘，排除
            if (!is_dir($mountPoint)) {
                continue;
            }
            $prev = $best[$device] ?? null;
            if ($prev === null || self::preferMount($mountPoint, $prev['mountPoint'])) {
                $best[$device] = ['mountPoint' => $mountPoint, 'fsType' => $fsType];
            }
        }

        $devices = array_keys($best);
        sort($devices);   // 设备名排序，保证多设备时返回顺序稳定（对齐 Go sort.Strings）
        $disks = [];
        foreach ($devices as $device) {
            $entry = self::diskEntry($device, $best[$device]['mountPoint'], $best[$device]['fsType']);
            if ($entry !== null) {
                $disks[] = $entry;
            }
        }

        // 兜底：无任何真实盘时取根分区（对齐 Go/py fallback）
        if (!$disks) {
            $entry = self::diskEntry('/', '/', 'rootfs');
            if ($entry !== null) {
                $disks[] = $entry;
            }
        }
        return $disks;
    }

    // 单挂载点容量项（disk_total_space/disk_free_space；取不到返回 null）
    private static function diskEntry(string $dirName, string $mountPoint, string $sysTypeName): ?array
    {
        try {
            $total = @disk_total_space($mountPoint);
            $free = @disk_free_space($mountPoint);
        } catch (\Throwable $e) {
            Logger::error('server', "读取磁盘容量失败 mount={$mountPoint}: {$e->getMessage()}\n" . $e->getTraceAsString());
            return null;
        }
        if ($total === false || $free === false || $total === null || $free === null) {
            return null;
        }
        $totalBytes = (float) $total;
        $freeBytes = (float) $free;
        $usedBytes = $totalBytes - $freeBytes;
        $usage = $totalBytes > 0 ? ($usedBytes / $totalBytes * 100) : 0.0;
        return [
            'dirName' => $dirName,
            'sysTypeName' => $sysTypeName,
            'typeName' => $mountPoint,
            'total' => self::toGb($totalBytes),
            'free' => self::toGb($freeBytes),
            'used' => self::toGb($usedBytes),
            'usage' => number_format($usage, 2, '.', ''),
        ];
    }

    // /proc/mounts 八进制转义还原（空格=\040 制表=\011 换行=\012 反斜杠=\134，对齐 Go unescapeMountField）
    private static function unescapeMountField(string $value): string
    {
        if (!str_contains($value, '\\')) {
            return $value;
        }
        $out = '';
        $len = strlen($value);
        for ($i = 0; $i < $len;) {
            if ($value[$i] === '\\' && $i + 3 < $len
                && ctype_digit($value[$i + 1]) && $value[$i + 1] <= '7'
                && ctype_digit($value[$i + 2]) && $value[$i + 2] <= '7'
                && ctype_digit($value[$i + 3]) && $value[$i + 3] <= '7') {
                $out .= chr(((int) $value[$i + 1] << 6) | ((int) $value[$i + 2] << 3) | (int) $value[$i + 3]);
                $i += 4;
                continue;
            }
            $out .= $value[$i];
            $i++;
        }
        return $out;
    }

    // 比较两个挂载点：段数少者优先，相同按字典序（对齐 Go/py preferMount）
    private static function preferMount(string $a, string $b): bool
    {
        $depthA = self::mountDepth($a);
        $depthB = self::mountDepth($b);
        return $depthA !== $depthB ? $depthA < $depthB : $a < $b;
    }

    // 挂载点深度（非空段数）
    private static function mountDepth(string $path): int
    {
        return count(array_filter(explode('/', $path), fn ($seg) => $seg !== ''));
    }

    // ========== 运行时（node 段）==========

    // 运行时信息（PHP 版 node 段：version/uptime/cwd/numGoroutine/loadAvg，对齐 py get_runtime）
    public static function getNode(): array
    {
        $uptime = self::uptimeSeconds();
        $days = intdiv($uptime, 86400);
        $hours = intdiv($uptime % 86400, 3600);
        $minutes = intdiv($uptime % 3600, 60);
        return [
            'version' => PHP_VERSION,
            'uptime' => "{$days}天{$hours}小时{$minutes}分钟",
            'cwd' => getcwd() ?: '',
            'numGoroutine' => 0,
            'loadAvg' => self::loadAvg(),
        ];
    }

    // 进程运行秒数（worker 进程无法精确取启动时刻，用 SERVER_API_REQUEST 起点的常驻进程估算；
    // 取 /proc/self/stat starttime 与 /proc/uptime 差值，缺失回退 0）。dashboard.process.uptime 复用此值
    public static function uptimeSeconds(): int
    {
        try {
            $statRaw = @file_get_contents('/proc/self/stat');
            $uptimeRaw = @file_get_contents('/proc/uptime');
            if ($statRaw === false || $uptimeRaw === false) {
                return 0;
            }
            // starttime 是 stat 第 22 字段（自系统启动起的 clock ticks）；comm 含空格故从末尾右括号后切
            $rparen = strrpos($statRaw, ')');
            $rest = $rparen === false ? $statRaw : substr($statRaw, $rparen + 1);
            $fields = preg_split('/\s+/', trim($rest));
            // 切掉 comm 后字段从 state(idx0) 起，starttime 原为第 22 字段 -> 此处 idx 19
            $startTicks = (float) ($fields[19] ?? 0);
            $clkTck = 100.0;   // _SC_CLK_TCK 常规为 100，PHP 无 sysconf；与 py time 口径足够近似
            $sysUptime = (float) explode(' ', trim($uptimeRaw))[0];
            $procUptime = $sysUptime - $startTicks / $clkTck;
            return $procUptime > 0 ? (int) $procUptime : 0;
        } catch (\Throwable $e) {
            Logger::error('server', "计算进程 uptime 失败: {$e->getMessage()}\n" . $e->getTraceAsString());
            return 0;
        }
    }

    // 系统负载（sys_getloadavg 前三列，缺失回退 0）
    private static function loadAvg(): array
    {
        $load = function_exists('sys_getloadavg') ? sys_getloadavg() : false;
        if (!is_array($load) || count($load) < 3) {
            return [0.0, 0.0, 0.0];
        }
        return [(float) $load[0], (float) $load[1], (float) $load[2]];
    }

    // ========== 工具 ==========

    // 字节转 GB 字符串（保留 2 位，对齐 NestJS toFixed(2)）
    private static function toGb(float $bytes): string
    {
        return number_format($bytes / (1024 * 1024 * 1024), 2, '.', '');
    }
}
