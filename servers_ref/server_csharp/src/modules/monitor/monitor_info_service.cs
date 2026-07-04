using System.Diagnostics;
using System.Globalization;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using SqlSugar;
using StackExchange.Redis;

using QAdmin.Config;

namespace QAdmin.Modules.Monitor;

// 系统监控信息服务：服务器(CPU/内存/磁盘)、MySQL 状态、Redis INFO、进程信息。
// 参考 server_go monitor_service.go；跨平台尽力采集，不可用指标给合理占位，不抛异常。
public sealed class MonitorInfoService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;
    private readonly AppConfig _cfg;
    private readonly Process _proc = Process.GetCurrentProcess();
    private static readonly DateTime _startUtc = DateTime.UtcNow;

    public MonitorInfoService(ISqlSugarClient db, IConnectionMultiplexer mux, AppConfig cfg)
    {
        _db = db;
        _mux = mux;
        _cfg = cfg;
    }

    private IDatabase Rdb => _mux.GetDatabase();
    private IServer Server => _mux.GetServer(_mux.GetEndPoints()[0]);

    // ========== Server Info ==========

    // 对齐 NestJS GET /monitor/server 与 dashboard.server：{ cpu, mem, sys, sysFiles, node }。
    // 单点失败由各采集器内部兜底（GetDiskInfo/ReadLoadAvg 自带 try/catch）。
    public Task<object> GetServerInfoAsync()
    {
        return Task.FromResult<object>(new
        {
            cpu = GetCpuInfo(),
            mem = GetMemInfo(),
            sys = GetSysInfo(),
            sysFiles = GetDiskInfo(),
            node = GetNodeInfo(),
        });
    }

    // CPU：跨平台用 ProcessorCount 作核数；使用率用进程 CPU 时间近似（无 /proc 时占位 "0"）
    private object GetCpuInfo()
    {
        var cpuNum = Environment.ProcessorCount;
        // 进程 CPU 占用：两次采样 TotalProcessorTime 差值 / 墙钟时间
        _proc.Refresh();
        var t1 = _proc.TotalProcessorTime;
        var w1 = DateTime.UtcNow;
        Thread.Sleep(150);
        _proc.Refresh();
        var t2 = _proc.TotalProcessorTime;
        var w2 = DateTime.UtcNow;
        var elapsedMs = (w2 - w1).TotalMilliseconds;
        var used = elapsedMs > 0 ? (t2 - t1).TotalMilliseconds / (elapsedMs * cpuNum) * 100 : 0;
        if (used < 0) used = 0;
        if (used > 100) used = 100;
        // .NET 跨平台无 per-mode CPU 拆分，sys 给占位 0；free 对齐 NestJS 公式 100 - user - system
        double sys = 0;
        var free = 100 - used - sys;
        return new
        {
            cpuNum,
            used = used.ToString("F2"),
            sys = sys.ToString("F2"),
            free = free.ToString("F2"),
        };
    }

    // 内存：跨平台用 GC.GetGCMemoryInfo().TotalAvailableMemoryBytes（系统可用上限近似）
    private object GetMemInfo()
    {
        var gcInfo = GC.GetGCMemoryInfo();
        long total = gcInfo.TotalAvailableMemoryBytes;
        if (total <= 0) total = _proc.WorkingSet64;
        long used = GC.GetTotalMemory(false);
        long free = total > used ? total - used : 0;
        var usage = total > 0 ? (double)used / total * 100 : 0;
        return new
        {
            total = ToGb(total),
            used = ToGb(used),
            free = ToGb(free),
            usage = usage.ToString("F2"),
        };
    }

    private object GetSysInfo()
    {
        return new
        {
            computerName = Environment.MachineName,
            osName = RuntimeInformation.OSDescription,
            computerIp = GetLocalIp(),
            osArch = RuntimeInformation.OSArchitecture.ToString(),
        };
    }

    // 磁盘：遍历就绪的固定盘
    private List<object> GetDiskInfo()
    {
        var list = new List<object>();
        try
        {
            foreach (var drive in DriveInfo.GetDrives())
            {
                if (!drive.IsReady) continue;
                if (drive.DriveType != DriveType.Fixed) continue;
                var total = drive.TotalSize;
                var free = drive.AvailableFreeSpace;
                var used = total - free;
                var usage = total > 0 ? (double)used / total * 100 : 0;
                list.Add(new
                {
                    dirName = drive.Name,
                    sysTypeName = drive.DriveFormat,
                    typeName = drive.DriveType.ToString(),
                    total = ToGb(total),
                    free = ToGb(free),
                    used = ToGb(used),
                    usage = usage.ToString("F2"),
                });
            }
        }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "磁盘信息采集失败"); }
        return list;
    }

    // Node 信息（对齐 NestJS getNode：title/version/uptime/execPath/cwd/argv/loadAvg）。
    // version 用 .NET 运行时描述（前端「Node」一项直接展示）；loadAvg 仅 Linux 有真实值。
    private object GetNodeInfo()
    {
        var uptimeSecs = (long)(DateTime.UtcNow - _startUtc).TotalSeconds;
        var days = uptimeSecs / 86400;
        var hours = (uptimeSecs % 86400) / 3600;
        var minutes = (uptimeSecs % 3600) / 60;
        return new
        {
            title = _proc.ProcessName,
            version = RuntimeInformation.FrameworkDescription,
            uptime = $"{days}天{hours}小时{minutes}分钟",
            execPath = Environment.ProcessPath ?? "",
            cwd = Directory.GetCurrentDirectory(),
            argv = string.Join(' ', Environment.GetCommandLineArgs()),
            loadAvg = ReadLoadAvg(),
        };
    }

    // ========== MySQL Status ==========

    public async Task<object> GetMysqlStatusAsync()
    {
        string version = "";
        int uptimeSeconds = 0, connections = 0, maxConnections = 0, threadsRunning = 0, queries = 0, slowQueries = 0, tableCount = 0;

        try
        {
            var verRows = await _db.Ado.SqlQueryAsync<string>("SELECT VERSION()");
            if (verRows.Count > 0) version = verRows[0] ?? "";
        }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "MySQL 版本查询失败"); }

        try
        {
            // SHOW GLOBAL STATUS 返回 Variable_name/Value 两列
            var statusRows = await _db.Ado.SqlQueryAsync<StatusRow>(
                "SHOW GLOBAL STATUS WHERE Variable_name IN ('Uptime','Threads_connected','Threads_running','Questions','Slow_queries')");
            foreach (var row in statusRows)
            {
                _ = int.TryParse(row.Value, out var val);
                switch (row.Variable_name)
                {
                    case "Uptime": uptimeSeconds = val; break;
                    case "Threads_connected": connections = val; break;
                    case "Threads_running": threadsRunning = val; break;
                    case "Questions": queries = val; break;
                    case "Slow_queries": slowQueries = val; break;
                }
            }
        }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "MySQL 全局状态查询失败"); }

        try
        {
            var maxRows = await _db.Ado.SqlQueryAsync<StatusRow>("SHOW VARIABLES LIKE 'max_connections'");
            if (maxRows.Count > 0) _ = int.TryParse(maxRows[0].Value, out maxConnections);
        }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "MySQL max_connections 查询失败"); }

        try
        {
            var cntRows = await _db.Ado.SqlQueryAsync<int>(
                "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema = DATABASE()");
            if (cntRows.Count > 0) tableCount = cntRows[0];
        }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "MySQL 表数量查询失败"); }

        var d = uptimeSeconds / 86400;
        var h = (uptimeSeconds % 86400) / 3600;
        var m = (uptimeSeconds % 3600) / 60;
        return new
        {
            version,
            uptime = $"{d}天{h}小时{m}分钟",
            uptimeSeconds,
            connections,
            maxConnections,
            threadsRunning,
            queries,
            slowQueries,
            tableCount,
        };
    }

    // SHOW STATUS/VARIABLES 行模型（列名固定 Variable_name/Value）
    private sealed class StatusRow
    {
        public string Variable_name { get; set; } = "";
        public string Value { get; set; } = "";
    }

    // ========== Redis Info ==========

    public async Task<object> GetRedisInfoAsync()
    {
        long dbSize = 0;
        var info = new Dictionary<string, string>();
        var commandStats = new List<object>();

        try { dbSize = (long)await Rdb.ExecuteAsync("DBSIZE"); }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "Redis DBSIZE 查询失败"); }

        try
        {
            var raw = (await Rdb.ExecuteAsync("INFO")).ToString();
            info = ParseRedisInfo(raw);
        }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "Redis INFO 查询失败"); }

        // commandStats：对齐 Go 版用 keyspace_hits/misses 两项（前端饼图）
        _ = int.TryParse(info.GetValueOrDefault("keyspace_hits"), out var hits);
        _ = int.TryParse(info.GetValueOrDefault("keyspace_misses"), out var misses);
        commandStats.Add(new { name = "命中成功", value = hits });
        commandStats.Add(new { name = "命中失败", value = misses });

        return new { info, dbSize, commandStats };
    }

    // ========== Process Info ==========

    public object GetProcessInfo()
    {
        _proc.Refresh();
        return new
        {
            memoryRss = _proc.WorkingSet64,
            heapUsed = GC.GetTotalMemory(false),
            heapTotal = GC.GetGCMemoryInfo().HeapSizeBytes,
            numThreads = _proc.Threads.Count,
            numGC = GC.CollectionCount(0) + GC.CollectionCount(1) + GC.CollectionCount(2),
            handles = _proc.HandleCount,
            uptime = (long)(DateTime.UtcNow - _startUtc).TotalSeconds,
        };
    }

    // 仪表盘 process 槽：结构对齐前端 pm（worker 快照同形）。计算 .NET 运行时能提供的真实指标：
    // 进程 CPU%（短窗口实测）、内存/GC、MySQL 连接池上限 + 服务端状态、Redis INFO。
    // eventLoop：.NET 无事件循环模型，固定 0（对齐 go/java/kotlin 同字段占位口径，跨语言聚合不报错）。
    // 这是当前进程的兜底实时指标；前端有 worker 在线时优先用 cluster.metrics，否则回落到此。
    public async Task<object> GetDashboardProcess()
    {
        _proc.Refresh();
        var rss = _proc.WorkingSet64;
        var heapUsed = GC.GetTotalMemory(false);
        var gcInfo = GC.GetGCMemoryInfo();
        var heapTotal = gcInfo.HeapSizeBytes > 0 ? gcInfo.HeapSizeBytes : heapUsed;
        var heapLimit = gcInfo.TotalAvailableMemoryBytes > 0 ? gcInfo.TotalAvailableMemoryBytes : heapUsed;

        // 进程 CPU%：短窗口 TotalProcessorTime 差分 / 墙钟（总 CPU ms / 墙钟 ms * 100，多核可 >100，与 NestJS cpuUsage 口径一致）
        var cpuStart = _proc.TotalProcessorTime;
        var wallStart = DateTime.UtcNow;
        await Task.Delay(100);
        _proc.Refresh();
        var cpuMs = (_proc.TotalProcessorTime - cpuStart).TotalMilliseconds;
        var wallMs = Math.Max(1, (DateTime.UtcNow - wallStart).TotalMilliseconds);
        var cpuPercent = Math.Round(cpuMs / wallMs * 100, 2);

        // GC 暂停：lastPauseMs/maxPauseMs 取最近一次 GC 的暂停段（GCMemoryInfo.PauseDurations），
        // totalPauseMs 用 GC.GetTotalPauseDuration() 进程累计真实值（net9+）
        double lastPauseMs = 0, maxPauseMs = 0;
        var pauseDurations = gcInfo.PauseDurations;
        for (var i = 0; i < pauseDurations.Length; i++)
        {
            var ms = pauseDurations[i].TotalMilliseconds;
            lastPauseMs = Math.Round(ms, 2);
            if (ms > maxPauseMs) maxPauseMs = Math.Round(ms, 2);
        }
        var totalPauseMs = Math.Round(GC.GetTotalPauseDuration().TotalMilliseconds, 2);

        var (mysqlServer, redis) = (await GetMysqlServerStatsAsync(), await GetRedisStatsAsync());

        return new
        {
            memory = new { rss, heapUsed, heapTotal, external = 0, arrayBuffers = 0, heapSizeLimit = heapLimit },
            cpu = new { percent = cpuPercent },
            uptime = (long)(DateTime.UtcNow - _startUtc).TotalSeconds,
            handles = _proc.HandleCount,
            // .NET 无事件循环；固定 0 占位（对齐 go/java/kotlin），不伪造数值
            eventLoop = new { mean = 0, p50 = 0, p99 = 0, max = 0 },
            // MySqlConnector 经 SqlSugar 不暴露实时池 total/free/queued；limit 取配置真实上限，余项 0（documented）
            mysqlPools = new { @default = new { total = 0, free = 0, queued = 0, limit = _cfg.Db.MaxPoolSize } },
            mysqlServer,
            redis,
            gc = new
            {
                majorCount = GC.CollectionCount(2),
                minorCount = GC.CollectionCount(0) + GC.CollectionCount(1),
                lastPauseMs,
                maxPauseMs,
                totalPauseMs,
            },
        };
    }

    // MySQL 服务端状态（对齐 NestJS mon_dashboard_process.getMysqlServerStats 的 SHOW STATUS 字段集与派生率）
    private async Task<object> GetMysqlServerStatsAsync()
    {
        var map = new Dictionary<string, double>();
        try
        {
            var rows = await _db.Ado.SqlQueryAsync<StatusRow>(
                "SHOW GLOBAL STATUS WHERE Variable_name IN ('Threads_connected','Threads_running','Slow_queries','Questions','Aborted_connects','Aborted_clients','Innodb_row_lock_current_waits','Innodb_row_lock_time_avg','Innodb_buffer_pool_read_requests','Innodb_buffer_pool_reads','Created_tmp_disk_tables','Created_tmp_tables')");
            foreach (var row in rows)
            {
                _ = double.TryParse(row.Value, NumberStyles.Any, CultureInfo.InvariantCulture, out var val);
                map[row.Variable_name] = val;
            }
        }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "MySQL 服务端状态查询失败"); }

        var bpReqs = map.GetValueOrDefault("Innodb_buffer_pool_read_requests");
        var bpReads = map.GetValueOrDefault("Innodb_buffer_pool_reads");
        var tmpDisk = map.GetValueOrDefault("Created_tmp_disk_tables");
        var tmpAll = map.GetValueOrDefault("Created_tmp_tables");
        return new
        {
            threadsConnected = (long)map.GetValueOrDefault("Threads_connected"),
            threadsRunning = (long)map.GetValueOrDefault("Threads_running"),
            slowQueries = (long)map.GetValueOrDefault("Slow_queries"),
            questions = (long)map.GetValueOrDefault("Questions"),
            abortedConnects = (long)map.GetValueOrDefault("Aborted_connects"),
            abortedClients = (long)map.GetValueOrDefault("Aborted_clients"),
            innodbRowLockWaits = (long)map.GetValueOrDefault("Innodb_row_lock_current_waits"),
            innodbRowLockTimeAvg = (long)map.GetValueOrDefault("Innodb_row_lock_time_avg"),
            bufferPoolHitRate = bpReqs > 0 ? Math.Round((bpReqs - bpReads) / bpReqs * 10000) / 100 : 0,
            tmpDiskTableRate = tmpAll > 0 ? Math.Round(tmpDisk / tmpAll * 10000) / 100 : 0,
        };
    }

    // Redis 状态（对齐 NestJS mon_dashboard_process.getRedisStats 的 INFO 字段集）
    private async Task<object> GetRedisStatsAsync()
    {
        var info = new Dictionary<string, string>();
        try
        {
            var raw = (await Rdb.ExecuteAsync("INFO")).ToString();
            info = ParseRedisInfo(raw);
        }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "Redis 状态查询失败"); }

        return new
        {
            connectedClients = ParseLong(info, "connected_clients"),
            usedMemory = ParseLong(info, "used_memory"),
            usedMemoryPeak = ParseLong(info, "used_memory_peak"),
            opsPerSec = ParseLong(info, "instantaneous_ops_per_sec"),
            blockedClients = ParseLong(info, "blocked_clients"),
            rejectedConnections = ParseLong(info, "rejected_connections"),
            keyspaceHits = ParseLong(info, "keyspace_hits"),
            keyspaceMisses = ParseLong(info, "keyspace_misses"),
            fragmentationRatio = ParseDouble(info, "mem_fragmentation_ratio"),
        };
    }

    private static long ParseLong(Dictionary<string, string> info, string key) =>
        long.TryParse(info.GetValueOrDefault(key), NumberStyles.Any, CultureInfo.InvariantCulture, out var v) ? v : 0;

    private static double ParseDouble(Dictionary<string, string> info, string key) =>
        double.TryParse(info.GetValueOrDefault(key), NumberStyles.Any, CultureInfo.InvariantCulture, out var v) ? v : 0;

    // ========== 辅助 ==========

    private static string ToGb(long bytes) => ((double)bytes / (1024 * 1024 * 1024)).ToString("F2");

    // 解析 Redis INFO 文本为 key=value（跳过注释/空行）
    private static Dictionary<string, string> ParseRedisInfo(string? raw)
    {
        var map = new Dictionary<string, string>();
        if (string.IsNullOrEmpty(raw)) return map;
        foreach (var line in raw.Split('\n'))
        {
            var trimmed = line.Trim();
            if (trimmed.Length == 0 || trimmed.StartsWith('#')) continue;
            var idx = trimmed.IndexOf(':');
            if (idx <= 0) continue;
            map[trimmed[..idx]] = trimmed[(idx + 1)..];
        }
        return map;
    }

    // 本机 IP：跳过 loopback / link-local，取首个 IPv4
    private static string GetLocalIp()
    {
        try
        {
            string? fallback = null;
            foreach (var ni in NetworkInterface.GetAllNetworkInterfaces())
            {
                if (ni.OperationalStatus != OperationalStatus.Up) continue;
                foreach (var ua in ni.GetIPProperties().UnicastAddresses)
                {
                    var ip = ua.Address;
                    if (ip.AddressFamily != AddressFamily.InterNetwork) continue;
                    if (IPAddress.IsLoopback(ip)) continue;
                    var bytes = ip.GetAddressBytes();
                    // 169.254.x.x 为 link-local，作兜底
                    if (bytes[0] == 169 && bytes[1] == 254) { fallback ??= ip.ToString(); continue; }
                    return ip.ToString();
                }
            }
            if (fallback != null) return fallback;
        }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "获取本机 IP 失败"); }
        return "127.0.0.1";
    }

    // 系统负载：仅 Linux 有 /proc/loadavg，其他平台占位 [0,0,0]
    private static double[] ReadLoadAvg()
    {
        try
        {
            if (RuntimeInformation.IsOSPlatform(OSPlatform.Linux) && File.Exists("/proc/loadavg"))
            {
                var fields = File.ReadAllText("/proc/loadavg").Split(' ', StringSplitOptions.RemoveEmptyEntries);
                if (fields.Length >= 3)
                    return new[]
                    {
                        double.TryParse(fields[0], out var a) ? a : 0,
                        double.TryParse(fields[1], out var b) ? b : 0,
                        double.TryParse(fields[2], out var c) ? c : 0,
                    };
            }
        }
        catch (Exception e) { Serilog.Log.ForContext<MonitorInfoService>().Warning(e, "读取系统负载失败"); }
        return new double[] { 0, 0, 0 };
    }
}
