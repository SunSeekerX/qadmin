using System.Diagnostics;
using System.Diagnostics.Tracing;
using System.Security.Cryptography;
using Microsoft.Diagnostics.NETCore.Client;
using Microsoft.Diagnostics.Tracing.Etlx;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Entities;
using QAdmin.Infrastructure.Worker;

namespace QAdmin.Modules.Monitor;

// 系统底座级性能诊断（对齐 NestJS MonDiagnosticsService）：CPU 采样 / 实时实测指标 / AI 诊断报告 / 诊断 Key 管理。
// CPU 采样用 .NET 原生 EventPipe（Microsoft-DotNETCore-SampleProfiler，~1ms 周期栈采样），
// 用 TraceEvent 转 etlx 后按栈顶帧（方法自身耗时）聚合 top N，与 NestJS V8 profiler 的「self time 占比」口径对齐。
public sealed class DiagnosticsService
{
    private readonly MonitorInfoService _info;
    private readonly WorkerRegistry _registry;
    private readonly IConnectionMultiplexer _mux;
    private readonly ISqlSugarClient _db;
    private readonly AppConfig _cfg;
    private readonly ILogger<DiagnosticsService> _logger;

    public DiagnosticsService(MonitorInfoService info, WorkerRegistry registry, IConnectionMultiplexer mux,
        ISqlSugarClient db, AppConfig cfg, ILogger<DiagnosticsService> logger)
    {
        _info = info;
        _registry = registry;
        _mux = mux;
        _db = db;
        _cfg = cfg;
        _logger = logger;
    }

    private IServer RedisServer => _mux.GetServer(_mux.GetEndPoints()[0]);

    // ========== CPU Profile（按需采样）==========

    // 全进程同时只允许一个采样（EventPipe 会话本身互斥，再加进程内闸防止并发请求）
    private static int _cpuProfileRunning;

    private const string SampleProvider = "Microsoft-DotNETCore-SampleProfiler";

    // 进程内对自身 pid 开 EventPipe 采样会话，seconds 秒后停止；用 TraceEvent 把 .nettrace 转 etlx，
    // 按每个 CPU 采样事件的栈顶帧统计命中数（= 方法自身耗时），合并后取 top N。
    // loc 用方法所在模块名（C# 进程内可靠拿不到源码行号，注于 note）；includeRaw 暂不内联二进制 nettrace（note 说明）。
    public async Task<object> RunCpuProfileAsync(int seconds, int top, bool includeRaw)
    {
        if (Interlocked.CompareExchange(ref _cpuProfileRunning, 1, 0) != 0)
            throw new ApiException("已有 CPU 采样进行中，请稍后再试");

        var nettrace = Path.Combine(Path.GetTempPath(), $"qadmin_cpu_{Environment.ProcessId}_{Guid.NewGuid():N}.nettrace");
        try
        {
            var client = new DiagnosticsClient(Environment.ProcessId);
            var providers = new[] { new EventPipeProvider(SampleProvider, EventLevel.Informational) };
            using var session = client.StartEventPipeSession(providers, requestRundown: true);

            // 后台把会话事件流落临时文件；采样窗口结束后 Stop 触发 rundown（方法符号）并收尾
            var copyTask = Task.Run(() =>
            {
                using var fs = File.Create(nettrace);
                session.EventStream.CopyTo(fs);
            });
            await Task.Delay(seconds * 1000);
            session.Stop();
            await copyTask;

            // includeRaw 对齐 NestJS 入参，但 .nettrace 为二进制不内联进 JSON（见结果 note）
            return ParseCpuProfile(nettrace, seconds, top);
        }
        finally
        {
            Interlocked.Exchange(ref _cpuProfileRunning, 0);
            try { if (File.Exists(nettrace)) File.Delete(nettrace); } catch (Exception e) { Console.Error.WriteLine(e); }
        }
    }

    // 解析 .nettrace：转 etlx → 遍历 SampleProfiler 采样事件 → 按栈顶帧（方法+模块）聚合命中数
    private Dictionary<string, object?> ParseCpuProfile(string nettrace, int seconds, int top)
    {
        var etlx = TraceLog.CreateFromEventPipeDataFile(nettrace);
        try
        {
            using var traceLog = new TraceLog(etlx);
            var merged = new Dictionary<string, (int hits, string fn, string loc)>();
            var totalSamples = 0;

            foreach (var ev in traceLog.Events)
            {
                if (ev.ProviderName != SampleProvider) continue;
                var csi = ev.CallStackIndex();
                if (csi == CallStackIndex.Invalid) continue;
                totalSamples++;

                // 栈顶帧 = 采样时刻正在执行的方法（自身耗时归属）
                var codeAddr = traceLog.CallStacks.CodeAddressIndex(csi);
                if (codeAddr == CodeAddressIndex.Invalid) continue;
                var methodIdx = traceLog.CodeAddresses.MethodIndex(codeAddr);
                var fn = methodIdx != MethodIndex.Invalid
                    ? traceLog.CodeAddresses.Methods.FullMethodName(methodIdx)
                    : "(unmanaged)";
                if (string.IsNullOrEmpty(fn)) fn = "(anonymous)";
                var loc = traceLog.CodeAddresses.ModuleFile(codeAddr)?.Name ?? "";

                var key = $"{fn}|{loc}";
                var cur = merged.TryGetValue(key, out var v) ? v : (0, fn, loc);
                merged[key] = (cur.Item1 + 1, fn, loc);
            }

            var totalMs = seconds * 1000;
            var denom = totalSamples > 0 ? totalSamples : 1;
            var hot = merged.Values
                .OrderByDescending(m => m.hits)
                .Take(top)
                .Select(m => (object)new
                {
                    pct = Math.Round((double)m.hits / denom * 100, 1),
                    ms = (int)Math.Round((double)m.hits / denom * totalMs),
                    fn = m.fn,
                    loc = m.loc,
                })
                .ToList();

            return new Dictionary<string, object?>
            {
                ["workerId"] = _registry.WorkerId,
                ["lang"] = WorkerRegistry.Lang,
                ["pid"] = Environment.ProcessId,
                ["seconds"] = seconds,
                ["totalSamples"] = totalSamples,
                ["totalMs"] = totalMs,
                ["hot"] = hot,
                ["note"] = "pct=自身耗时占比(栈顶帧命中数/总采样数)；loc=方法所在模块(C# 进程内采样不解析源码行号)；多 worker 部署下本结果仅代表 workerId 这一个进程，重复请求可覆盖其他 worker。EventPipe 采样周期约 1ms，raw(.nettrace) 为二进制不内联",
            };
        }
        finally
        {
            try { if (File.Exists(etlx)) File.Delete(etlx); } catch (Exception e) { Console.Error.WriteLine(e); }
        }
    }

    // ========== 实时运行指标（1 秒窗口实测）==========

    // CPU% 用 Process.TotalProcessorTime 差分现采现算（单核 100% 为满，与 NestJS cpuUsage 口径一致）
    public async Task<object> GetRealtimeStatsAsync()
    {
        var proc = Process.GetCurrentProcess();
        var cpuStart = proc.TotalProcessorTime;
        var sw = Stopwatch.StartNew();
        await Task.Delay(1000);
        sw.Stop();
        proc.Refresh();
        var cpuMs = (proc.TotalProcessorTime - cpuStart).TotalMilliseconds;
        var elapsedMs = Math.Max(1, sw.Elapsed.TotalMilliseconds);
        var cpuPercent = Math.Round(cpuMs / elapsedMs * 100, 1);

        var rss = proc.WorkingSet64;
        var heapUsed = GC.GetTotalMemory(false);
        var uptimeSec = (long)(DateTime.UtcNow - proc.StartTime.ToUniversalTime()).TotalSeconds;
        // .NET 无事件循环模型；用全核归一的 processCpuLoad 作二级负载信号（对齐 java/kotlin 字段口径，前端二级卡自适应展示）
        var cores = Math.Max(1, Environment.ProcessorCount);
        var processCpuLoad = Math.Round(Math.Min(1.0, cpuMs / elapsedMs / cores), 3);
        return new
        {
            workerId = _registry.WorkerId,
            lang = WorkerRegistry.Lang,
            pid = Environment.ProcessId,
            uptimeSec,
            cpuPercent,
            processCpuLoad,
            memory = new { rss, heapUsed, heapTotal = heapUsed, external = 0 },
        };
    }

    // ========== Redis 慢日志 ==========

    private async Task<List<object>> GetRedisSlowLogAsync(int count)
    {
        try
        {
            var raw = await RedisServer.ExecuteAsync("SLOWLOG", "GET", count.ToString());
            var entries = (RedisResult[]?)raw ?? Array.Empty<RedisResult>();
            var list = new List<object>(entries.Length);
            foreach (var entry in entries)
            {
                var fields = (RedisResult[]?)entry;
                if (fields == null || fields.Length < 4) continue;
                var cmdParts = (RedisResult[]?)fields[3];
                var command = cmdParts != null ? string.Join(' ', cmdParts.Select(p => p.ToString())) : fields[3].ToString();
                list.Add(new
                {
                    id = (long)fields[0],
                    timestamp = (long)fields[1],
                    durationUs = (long)fields[2],
                    command,
                });
            }
            return list;
        }
        catch (Exception e)
        {
            Console.Error.WriteLine(e);
            _logger.LogWarning("Redis SLOWLOG 获取失败: {Msg}", e.Message);
            return new List<object>();
        }
    }

    // ========== AI 诊断报告（一次拿全）==========

    public async Task<object> GetAiReportAsync()
    {
        var realtime = await GetRealtimeStatsAsync();
        var metrics = await _info.GetDashboardProcess();
        return new
        {
            generatedAt = DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ss.fffZ"),
            realtime,
            metrics,
            // 本基座无慢查询收集器（NestJS 专有），返回空数组保持形状
            slowQueries = Array.Empty<object>(),
            redisSlowLog = await GetRedisSlowLogAsync(20),
            hint = "cpuPercent 异常时，用 cpu-profile?seconds=10 采样定位方法级热点",
        };
    }

    // ========== AI 诊断 Key ==========

    private const string DiagKeyConfig = "mon_diag_api_key";

    public async Task<string?> GetDiagKeyAsync()
    {
        var value = await _db.Queryable<SysConfig>()
            .Where(c => c.ConfigKey == DiagKeyConfig).Select(c => c.ConfigValue).FirstAsync();
        return string.IsNullOrEmpty(value) ? null : value;
    }

    public async Task<string> RegenerateDiagKeyAsync()
    {
        var key = "diag_" + Convert.ToHexString(RandomNumberGenerator.GetBytes(24)).ToLowerInvariant();
        var now = TimeUtil.NowUtc;
        var existing = await _db.Queryable<SysConfig>().AnyAsync(c => c.ConfigKey == DiagKeyConfig);
        if (existing)
        {
            await _db.Updateable<SysConfig>()
                .SetColumns(c => new SysConfig { ConfigValue = key, UpdateTime = now })
                .Where(c => c.ConfigKey == DiagKeyConfig).ExecuteCommandAsync();
        }
        else
        {
            await _db.Insertable(new SysConfig
            {
                ConfigName = "AI 诊断接口访问 Key",
                ConfigKey = DiagKeyConfig,
                ConfigValue = key,
                ConfigType = "N",
                Remark = "持有者可免登录访问 /api-cs/monitor/diag/*",
                CreateTime = now,
                UpdateTime = now,
            }).ExecuteCommandAsync();
        }
        _logger.LogInformation("AI 诊断 Key 已{Action}", existing ? "重置" : "生成");
        return key;
    }

    // 公开通道鉴权：env 关 → 404（不暴露端点存在）；key 不符 → 401
    public async Task AssertDiagKeyAsync(string? key)
    {
        if (!_cfg.App.MonDiagPublicEnabled) throw new ApiException("", 404);
        var expected = await GetDiagKeyAsync();
        if (string.IsNullOrEmpty(expected) || string.IsNullOrEmpty(key) || key != expected)
            throw new ApiException("诊断 Key 无效或未配置", 401);
    }
}
