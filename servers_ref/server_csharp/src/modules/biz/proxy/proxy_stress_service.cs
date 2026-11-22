using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using Microsoft.AspNetCore.Http;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Infrastructure.Redis;
using QAdmin.Modules.System;

namespace QAdmin.Modules.Biz;

// 代理压测。权威：NestJS proxy_stress.service.ts（任务态全存 Redis，任何 worker 可服务 SSE/stop）。
// 进度/结果 JSON 字段名为前端契约，逐字对齐。MAX_CONCURRENT_TASKS=2。
// 负载生成用 ProxyHttp（走代理）+ 受控并发。socks_diag 的握手分阶段计时 .NET 难精确拆分 → best-effort + note。
public sealed class ProxyStressService : IDisposable
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;

    // 本 worker 上运行中的任务（abort + TTL 续租）
    private sealed class LocalTask
    {
        public int TenantId;
        public CancellationTokenSource Cts = new();
        public Timer? RenewTimer;
        public bool ShutdownStopped;
    }
    private readonly Dictionary<string, LocalTask> _local = new();
    private readonly object _lock = new();
    private ISubscriber? _stopSub;

    private const int RenewIntervalMs = 60_000;

    public ProxyStressService(ISqlSugarClient db, IConnectionMultiplexer mux)
    {
        _db = db;
        _mux = mux;
        SubscribeStop();
    }

    private IDatabase Redis => _mux.GetDatabase();

    // 跨 worker 停止信号订阅：psubscribe stop:*，本地有该任务则 abort
    private void SubscribeStop()
    {
        _stopSub = _mux.GetSubscriber();
        _stopSub.Subscribe(RedisChannel.Pattern(ProxyStressKeys.StopPattern), (channel, _) =>
        {
            var ch = channel.ToString();
            var taskId = ch[(ch.LastIndexOf(':') + 1)..];
            lock (_lock) { if (_local.TryGetValue(taskId, out var t)) t.Cts.Cancel(); }
        });
    }

    // ========== 预设目标 ==========

    public object GetPresetTargets() => new object[]
    {
        new { id = "google", label = "Google", url = "https://www.google.com", method = "HEAD" },
        new { id = "cloudflare", label = "Cloudflare", url = "https://1.1.1.1/cdn-cgi/trace", method = "GET" },
        new { id = "openai", label = "OpenAI API", url = "https://api.openai.com/v1/models", method = "GET" },
        new { id = "anthropic", label = "Anthropic API", url = "https://api.anthropic.com/v1/messages", method = "GET" },
        new { id = "gemini", label = "Gemini API", url = "https://generativelanguage.googleapis.com/$discovery/rest", method = "GET" },
        new { id = "httpbin", label = "HTTPBin", url = "https://httpbin.org/get", method = "GET" },
    };

    // ========== 启动 / 停止 / 列表 ==========

    private static int Clamp(int? val, int min, int def, int max)
    {
        var v = val ?? def;
        return Math.Min(Math.Max(v, min), max);
    }

    public async Task<object> StartTaskAsync(StressTestRequest req)
    {
        // 校验 + 夹取
        var validModes = new[] { "count", "duration", "step", "bandwidth", "explore", "socks_diag" };
        if (!validModes.Contains(req.Mode)) throw new ApiException("无效的压测模式", 400);
        var proxy = await _db.Queryable<BizProxy>().InSingleAsync(req.ProxyId);
        if (proxy == null) throw BizErrors.BizError("NOT_FOUND");
        var tenantId = ProxyTenant.Id;
        var indexKey = ProxyStressKeys.TenantTasks(tenantId);

        req.TargetUrl = string.IsNullOrEmpty(req.TargetUrl) ? "https://www.google.com" : req.TargetUrl;
        var method = (req.Method ?? "HEAD").ToUpperInvariant();
        if (!new[] { "HEAD", "GET", "POST", "PUT", "DELETE", "OPTIONS" }.Contains(method)) method = "HEAD";
        req.Method = method;
        req.Concurrency = Clamp(req.Concurrency, 1, 10, 500);
        req.TotalCount = Clamp(req.TotalCount, 1, 100, 100000);
        req.DurationSec = Clamp(req.DurationSec, 1, 10, 300);
        req.TimeoutSec = Clamp(req.TimeoutSec, 1, 15, 60);
        req.StepSeconds = Clamp(req.StepSeconds, 5, 10, 60);
        req.BandwidthUrl = string.IsNullOrEmpty(req.BandwidthUrl) ? "https://speed.cloudflare.com/__down?bytes=10000000" : req.BandwidthUrl;
        req.BandwidthSamples = Clamp(req.BandwidthSamples, 1, 3, 20);
        req.ErrorThreshold = Clamp(req.ErrorThreshold, 1, 15, 100);
        req.LatencyThreshold = Clamp(req.LatencyThreshold, 100, 5000, 30000);
        req.SocksSamples = Clamp(req.SocksSamples, 1, 5, 20);
        req.KeepAliveSec = Clamp(req.KeepAliveSec, 5, 30, 120);
        var steps = (req.Steps is { Count: > 0 } ? req.Steps : new List<int> { 10, 50, 100, 200 })
            .Take(10).Select(s => Math.Min(Math.Max(s, 1), 1000)).ToList();
        req.Steps = steps;

        // 并发上限
        var active = await Redis.StringIncrementAsync(ProxyStressKeys.ActiveCount);
        if (active > ProxyStressKeyLimits.MaxConcurrentTasks)
        {
            await Redis.StringDecrementAsync(ProxyStressKeys.ActiveCount);
            throw new ApiException($"最多同时运行 {ProxyStressKeyLimits.MaxConcurrentTasks} 个压测任务", 400);
        }
        await Redis.KeyExpireAsync(ProxyStressKeys.ActiveCount, TimeSpan.FromSeconds(ProxyStressKeyTtl.ActiveCountSeconds));

        var taskId = RandomHex();
        var ticket = RandomHex();
        var local = new LocalTask { TenantId = tenantId };
        lock (_lock) { _local[taskId] = local; }
        local.RenewTimer = new Timer(async _ =>
        {
            try
            {
                await Redis.KeyExpireAsync(ProxyStressKeys.Task(taskId), TimeSpan.FromSeconds(ProxyStressKeyTtl.TaskSeconds));
                await Redis.KeyExpireAsync(indexKey, TimeSpan.FromSeconds(ProxyStressKeyTtl.TaskSeconds));
                await Redis.KeyExpireAsync(ProxyStressKeys.ActiveCount, TimeSpan.FromSeconds(ProxyStressKeyTtl.ActiveCountSeconds));
            }
            catch (Exception e) { Serilog.Log.ForContext<ProxyStressService>().Warning(e, "压测任务 TTL 续租失败"); }
        }, null, RenewIntervalMs, RenewIntervalMs);

        var taskKey = ProxyStressKeys.Task(taskId);
        await Redis.HashSetAsync(taskKey, new HashEntry[]
        {
            new("status", "running"), new("ticket", ticket),
            new("tenantId", tenantId),
            new("createdAt", DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()),
            new("proxyId", req.ProxyId), new("mode", req.Mode),
        });
        await Redis.KeyExpireAsync(taskKey, TimeSpan.FromSeconds(ProxyStressKeyTtl.TaskSeconds));
        await Redis.SetAddAsync(indexKey, taskId);
        await Redis.KeyExpireAsync(indexKey, TimeSpan.FromSeconds(ProxyStressKeyTtl.TaskSeconds));

        // 异步跑，不 await
        _ = Task.Run(() => RunTaskAsync(taskId, proxy, req, local));
        return new { taskId, ticket };
    }

    private async Task RunTaskAsync(string taskId, BizProxy proxy, StressTestRequest req, LocalTask local)
    {
        var taskKey = ProxyStressKeys.Task(taskId);
        try
        {
            async Task OnProgress(JsonObject snap)
            {
                await Redis.PublishAsync(RedisChannel.Literal(ProxyStressKeys.ProgressChannel(taskId)), snap.ToJsonString());
            }
            var result = await RunStressTestAsync(proxy, req, local.Cts.Token, OnProgress);
            if (local.ShutdownStopped) { Cleanup(taskId); return; }
            var status = local.Cts.IsCancellationRequested ? "stopped" : "done";
            await Redis.HashSetAsync(taskKey, new HashEntry[] { new("status", status), new("result", result.ToJsonString()) });
            await Redis.KeyExpireAsync(taskKey, TimeSpan.FromSeconds(ProxyStressKeyTtl.TaskSeconds));
            await PublishFrame(taskId, status, result);
        }
        catch (Exception e)
        {
            Serilog.Log.ForContext<ProxyStressService>().Error(e, "压测任务执行失败");
            if (local.ShutdownStopped) { Cleanup(taskId); return; }
            await Redis.HashSetAsync(taskKey, new HashEntry[] { new("status", "error"), new("error", e.Message) });
            await Redis.KeyExpireAsync(taskKey, TimeSpan.FromSeconds(ProxyStressKeyTtl.TaskSeconds));
            await PublishFrame(taskId, "error", new JsonObject { ["error"] = e.Message });
        }
        finally
        {
            Cleanup(taskId);
            await Redis.SetRemoveAsync(ProxyStressKeys.TenantTasks(local.TenantId), taskId);
            await Redis.StringDecrementAsync(ProxyStressKeys.ActiveCount);
        }
    }

    private async Task PublishFrame(string taskId, string type, JsonNode data)
    {
        var frame = new JsonObject { ["type"] = type, ["data"] = data.DeepClone() };
        await Redis.PublishAsync(RedisChannel.Literal(ProxyStressKeys.ProgressChannel(taskId)), frame.ToJsonString());
    }

    private void Cleanup(string taskId)
    {
        lock (_lock)
        {
            if (_local.TryGetValue(taskId, out var t)) { t.RenewTimer?.Dispose(); _local.Remove(taskId); }
        }
    }

    public async Task<string?> StopTaskAsync(string taskId)
    {
        var fields = await Redis.HashGetAsync(ProxyStressKeys.Task(taskId), new RedisValue[] { "tenantId", "status" });
        if (fields[1].IsNullOrEmpty || (int.TryParse(fields[0].ToString(), out var owner) ? owner : 0) != ProxyTenant.Id)
            throw BizErrors.BizError("NOT_FOUND");
        lock (_lock) { if (_local.TryGetValue(taskId, out var t)) { t.Cts.Cancel(); return null; } }
        var status = fields[1];
        if (status.IsNullOrEmpty || status != "running") return null;
        await Redis.PublishAsync(RedisChannel.Literal(ProxyStressKeys.StopChannel(taskId)), "stop");
        return null;
    }

    public async Task<List<object>> ListTasksAsync()
    {
        var tenantId = ProxyTenant.Id;
        var indexKey = ProxyStressKeys.TenantTasks(tenantId);
        var taskIds = await Redis.SetMembersAsync(indexKey);
        var tasks = new List<(long createdAt, object obj)>();
        var stale = new List<RedisValue>();
        foreach (var ids in taskIds.Chunk(500))
        {
            var rows = await Task.WhenAll(ids.Select(id => Redis.HashGetAllAsync(ProxyStressKeys.Task(id.ToString()))));
            for (var i = 0; i < ids.Length; i++)
            {
                var map = rows[i].ToDictionary(e => e.Name.ToString(), e => e.Value.ToString());
                int.TryParse(map.GetValueOrDefault("tenantId", "0"), out var owner);
                if (map.GetValueOrDefault("status") != "running" || owner != tenantId) { stale.Add(ids[i]); continue; }
                var taskId = ids[i].ToString();
                long.TryParse(map.GetValueOrDefault("createdAt", "0"), out var createdAt);
                int.TryParse(map.GetValueOrDefault("proxyId", "0"), out var pid);
                tasks.Add((createdAt, new { taskId, status = "running", createdAt, proxyId = pid, mode = map.GetValueOrDefault("mode", "") }));
            }
        }
        if (stale.Count > 0) await Redis.SetRemoveAsync(indexKey, stale.ToArray());
        return tasks.OrderByDescending(t => t.createdAt).Select(t => t.obj).ToList();
    }

    // ========== SSE ==========

    public async Task StreamSseAsync(string taskId, string? ticket, HttpResponse res)
    {
        var taskKey = ProxyStressKeys.Task(taskId);
        var data = await Redis.HashGetAllAsync(taskKey);
        var map = data.ToDictionary(e => e.Name.ToString(), e => e.Value.ToString());
        if (!map.ContainsKey("status")) { res.StatusCode = 404; await res.WriteAsJsonAsync(new { error = "任务不存在" }); return; }
        if (string.IsNullOrEmpty(ticket) || ticket != map.GetValueOrDefault("ticket")) { res.StatusCode = 403; await res.WriteAsJsonAsync(new { error = "ticket 无效" }); return; }

        res.Headers["Content-Type"] = "text/event-stream";
        res.Headers["Cache-Control"] = "no-cache";
        res.Headers["Connection"] = "keep-alive";
        res.Headers["X-Accel-Buffering"] = "no";

        var terminal = new[] { "done", "error", "stopped" };
        async Task WriteFrame(string json) { await res.WriteAsync($"data: {json}\n\n"); await res.Body.FlushAsync(); }

        // connected 帧
        var status = map.GetValueOrDefault("status", "");
        await WriteFrame(new JsonObject { ["type"] = "connected", ["data"] = new JsonObject { ["taskId"] = taskId, ["status"] = status } }.ToJsonString());

        if (terminal.Contains(status))
        {
            await WriteTerminalFrame(WriteFrame, map, status);
            return;
        }

        var done = new TaskCompletionSource();
        var sub = _mux.GetSubscriber();
        var channel = RedisChannel.Literal(ProxyStressKeys.ProgressChannel(taskId));
        await sub.SubscribeAsync(channel, async (_, message) =>
        {
            try
            {
                var json = message.ToString();
                await WriteFrame(json);
                var type = JsonNode.Parse(json)?["type"]?.GetValue<string>();
                if (type != null && terminal.Contains(type)) done.TrySetResult();
            }
            catch (Exception e) { Serilog.Log.ForContext<ProxyStressService>().Warning(e, "SSE 推送失败"); done.TrySetResult(); }
        });

        // 订阅后再查一次（race-window catch-up）
        var data2 = await Redis.HashGetAllAsync(taskKey);
        var map2 = data2.ToDictionary(e => e.Name.ToString(), e => e.Value.ToString());
        var status2 = map2.GetValueOrDefault("status", "");
        if (terminal.Contains(status2)) { await WriteTerminalFrame(WriteFrame, map2, status2); done.TrySetResult(); }

        // 等待终止帧或客户端断开
        res.HttpContext.RequestAborted.Register(() => done.TrySetResult());
        await done.Task;
        await sub.UnsubscribeAsync(channel);
    }

    private static async Task WriteTerminalFrame(Func<string, Task> write, Dictionary<string, string> map, string status)
    {
        if (map.TryGetValue("result", out var result) && !string.IsNullOrEmpty(result))
            await write(new JsonObject { ["type"] = status, ["data"] = JsonNode.Parse(result) }.ToJsonString());
        else if (map.TryGetValue("error", out var error))
            await write(new JsonObject { ["type"] = status, ["data"] = new JsonObject { ["error"] = error } }.ToJsonString());
    }

    // ========== 负载生成 ==========

    private async Task<JsonObject> RunStressTestAsync(BizProxy proxy, StressTestRequest req, CancellationToken ct, Func<JsonObject, Task> onProgress)
    {
        return req.Mode switch
        {
            "count" => await RunCountOrDurationMode(proxy, req, ct, onProgress, duration: false),
            "duration" => await RunCountOrDurationMode(proxy, req, ct, onProgress, duration: true),
            "step" => await RunStepMode(proxy, req, ct, onProgress, explore: false),
            "explore" => await RunStepMode(proxy, req, ct, onProgress, explore: true),
            "bandwidth" => await RunBandwidthMode(proxy, req, ct, onProgress),
            "socks_diag" => await RunSocksDiagMode(proxy, req, ct, onProgress),
            _ => throw new ApiException("无效的压测模式", 400),
        };
    }

    // 延迟收集器
    private sealed class Collector
    {
        public readonly List<double> Latencies = new();
        public int Success;
        public int Fail;
        public readonly Dictionary<string, int> ErrorBreakdown = new();
        private readonly object _l = new();

        public void RecordSuccess(double ms) { lock (_l) { Latencies.Add(ms); Success++; } }
        public void RecordError(string type, double ms)
        {
            lock (_l)
            {
                if (ms > 0) Latencies.Add(ms);
                Fail++;
                ErrorBreakdown[type] = ErrorBreakdown.GetValueOrDefault(type) + 1;
            }
        }
        public void Merge(Collector o)
        {
            lock (_l)
            {
                Latencies.AddRange(o.Latencies); Success += o.Success; Fail += o.Fail;
                foreach (var kv in o.ErrorBreakdown) ErrorBreakdown[kv.Key] = ErrorBreakdown.GetValueOrDefault(kv.Key) + kv.Value;
            }
        }
    }

    private static int PercentileIndex(int n, int p) => Math.Clamp((int)Math.Floor((double)n * p / 100) - 1, 0, n - 1);

    private static (int min, int avg, int p50, int p95, int p99, int max, double stdDev) ComputeStats(List<double> latencies)
    {
        if (latencies.Count == 0) return (0, 0, 0, 0, 0, 0, 0);
        var sorted = latencies.OrderBy(x => x).ToList();
        var n = sorted.Count;
        var avg = (int)Math.Round(sorted.Average());
        var variance = sorted.Sum(v => (v - avg) * (v - avg)) / n;
        return ((int)sorted[0], avg, (int)sorted[PercentileIndex(n, 50)], (int)sorted[PercentileIndex(n, 95)],
            (int)sorted[PercentileIndex(n, 99)], (int)sorted[n - 1], Round2(Math.Sqrt(variance)));
    }

    private static double Round2(double n) => Math.Round(n * 100) / 100;

    private static string RandomHex() => Convert.ToHexString(RandomNumberGenerator.GetBytes(16)).ToLowerInvariant();

    private static string ClassifyError(Exception e)
    {
        var m = (e.Message + " " + (e.InnerException?.Message ?? "")).ToLowerInvariant();
        if (e is TaskCanceledException or OperationCanceledException || m.Contains("timeout") || m.Contains("timed out")) return "timeout";
        if (m.Contains("refused")) return "conn_refused";
        if (m.Contains("socks")) return "socks_error";
        if (m.Contains("tls") || m.Contains("ssl") || m.Contains("cert") || m.Contains("x509")) return "tls_error";
        if (m.Contains("no such host") || m.Contains("getaddrinfo") || m.Contains("name or service")) return "dns_error";
        if (m.Contains("reset") || m.Contains("eof") || m.Contains("closed")) return "conn_reset";
        if (m.Contains("too many open") || m.Contains("emfile")) return "fd_exhaustion";
        return "other";
    }

    // 发一个请求
    private static async Task DoRequest(HttpClient http, StressTestRequest req, Collector c, CancellationToken ct)
    {
        var sw = Stopwatch.StartNew();
        try
        {
            using var msg = new HttpRequestMessage(new HttpMethod(req.Method!), req.TargetUrl);
            var resp = await http.SendAsync(msg, HttpCompletionOption.ResponseContentRead, ct);
            sw.Stop();
            var code = (int)resp.StatusCode;
            if (code is >= 200 and < 400) c.RecordSuccess(sw.ElapsedMilliseconds);
            else c.RecordError($"http_{code}", sw.ElapsedMilliseconds);
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested) { /* 主动停止，忽略 */ }
        catch (Exception e) { sw.Stop(); c.RecordError(ClassifyError(e), sw.ElapsedMilliseconds); }
    }

    private JsonObject BuildResult(BizProxy proxy, StressTestRequest req, Collector c, long elapsedMs, int concurrency)
    {
        var total = c.Success + c.Fail;
        var s = ComputeStats(c.Latencies);
        var errorBreakdown = new JsonObject();
        foreach (var kv in c.ErrorBreakdown) errorBreakdown[kv.Key] = kv.Value;
        return new JsonObject
        {
            ["proxyId"] = proxy.Id,
            ["proxyName"] = proxy.Name,
            ["proxyUrl"] = ProxyHealthService.MaskProxyUrl(proxy.Url),
            ["targetUrl"] = req.TargetUrl,
            ["mode"] = req.Mode,
            ["durationMs"] = elapsedMs,
            ["concurrency"] = concurrency,
            ["totalRequests"] = total,
            ["successCount"] = c.Success,
            ["failCount"] = c.Fail,
            ["errorRate"] = total > 0 ? Round2((double)c.Fail / total * 100) : 0,
            ["latencyMin"] = s.min,
            ["latencyAvg"] = s.avg,
            ["latencyP50"] = s.p50,
            ["latencyP95"] = s.p95,
            ["latencyP99"] = s.p99,
            ["latencyMax"] = s.max,
            ["latencyStdDev"] = s.stdDev,
            ["rps"] = elapsedMs > 0 ? Round2((double)total / elapsedMs * 1000) : 0,
            ["errorBreakdown"] = errorBreakdown,
        };
    }

    private JsonObject BuildStepResult(Collector c, long durationMs, int concurrency)
    {
        var total = c.Success + c.Fail;
        var s = ComputeStats(c.Latencies);
        var errorBreakdown = new JsonObject();
        foreach (var kv in c.ErrorBreakdown) errorBreakdown[kv.Key] = kv.Value;
        return new JsonObject
        {
            ["concurrency"] = concurrency,
            ["durationMs"] = durationMs,
            ["totalRequests"] = total,
            ["successCount"] = c.Success,
            ["failCount"] = c.Fail,
            ["errorRate"] = total > 0 ? Round2((double)c.Fail / total * 100) : 0,
            ["latencyAvg"] = s.avg,
            ["latencyP50"] = s.p50,
            ["latencyP95"] = s.p95,
            ["latencyP99"] = s.p99,
            ["latencyMax"] = s.max,
            ["latencyStdDev"] = s.stdDev,
            ["rps"] = durationMs > 0 ? Round2((double)total / durationMs * 1000) : 0,
            ["errorBreakdown"] = errorBreakdown,
        };
    }

    private JsonObject Snapshot(Collector c, int total, int concurrency, long startMs)
    {
        var completed = c.Success + c.Fail;
        var elapsedMs = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() - startMs;
        var elapsedSec = elapsedMs / 1000.0;
        var s = ComputeStats(c.Latencies);
        return new JsonObject
        {
            ["type"] = "progress",
            ["completed"] = completed,
            ["total"] = total,
            ["rps"] = elapsedSec > 0 ? Round2(completed / elapsedSec) : 0,
            ["errorRate"] = completed > 0 ? Round2((double)c.Fail / completed * 100) : 0,
            ["latencyAvg"] = s.avg,
            ["latencyP95"] = s.p95,
            ["concurrency"] = concurrency,
            ["elapsedMs"] = elapsedMs,
        };
    }

    // count / duration 模式
    private async Task<JsonObject> RunCountOrDurationMode(BizProxy proxy, StressTestRequest req, CancellationToken ct, Func<JsonObject, Task> onProgress, bool duration)
    {
        var c = new Collector();
        var concurrency = req.Concurrency!.Value;
        var total = duration ? 0 : req.TotalCount!.Value;
        var startMs = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        var sw = Stopwatch.StartNew();
        using var http = ProxyHttp.Create(proxy.Url, req.TimeoutSec!.Value * 1000);

        using var progressCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        var progressTask = Task.Run(async () =>
        {
            while (!progressCts.IsCancellationRequested)
            {
                try { await Task.Delay(1000, progressCts.Token); } catch { break; }
                await onProgress(Snapshot(c, total, concurrency, startMs));
            }
        });

        if (duration) await RunForDuration(req.DurationSec!.Value * 1000, concurrency, () => DoRequest(http, req, c, ct), ct);
        else await RunConcurrent(req.TotalCount!.Value, concurrency, () => DoRequest(http, req, c, ct), ct);

        sw.Stop();
        progressCts.Cancel();
        try { await progressTask; } catch { }
        return BuildResult(proxy, req, c, sw.ElapsedMilliseconds, concurrency);
    }

    // step / explore 模式
    private async Task<JsonObject> RunStepMode(BizProxy proxy, StressTestRequest req, CancellationToken ct, Func<JsonObject, Task> onProgress, bool explore)
    {
        var allCollector = new Collector();
        var stepResults = new JsonArray();
        var totalSw = Stopwatch.StartNew();
        using var http = ProxyHttp.Create(proxy.Url, req.TimeoutSec!.Value * 1000);
        var lastConcurrency = 0;
        var maxConcurrency = 0;

        if (!explore)
        {
            foreach (var concurrency in req.Steps!)
            {
                if (concurrency < 1 || ct.IsCancellationRequested) continue;
                lastConcurrency = concurrency;
                var stepRes = await RunOneStep(http, req, allCollector, concurrency, req.StepSeconds!.Value * 1000, ct, onProgress);
                stepResults.Add(stepRes.DeepClone());
                var frame = new JsonObject { ["type"] = "step_complete", ["data"] = stepRes.DeepClone() };
                await onProgress(frame);
            }
            var result = BuildResult(proxy, req, allCollector, totalSw.ElapsedMilliseconds, lastConcurrency);
            result["steps"] = stepResults;
            return result;
        }
        else
        {
            var deadline = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() + req.DurationSec!.Value * 1000;
            var concurrency = 5;
            while (!ct.IsCancellationRequested && DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() < deadline)
            {
                var remainMs = (int)Math.Min(req.StepSeconds!.Value * 1000, deadline - DateTimeOffset.UtcNow.ToUnixTimeMilliseconds());
                if (remainMs <= 0) break;
                lastConcurrency = concurrency;
                var stepRes = await RunOneStep(http, req, allCollector, concurrency, remainMs, ct, onProgress);
                stepResults.Add(stepRes.DeepClone());
                await onProgress(new JsonObject { ["type"] = "step_complete", ["data"] = stepRes.DeepClone() });
                var errRate = stepRes["errorRate"]!.GetValue<double>();
                var p95 = stepRes["latencyP95"]!.GetValue<int>();
                if (errRate > req.ErrorThreshold!.Value || p95 > req.LatencyThreshold!.Value) break;
                maxConcurrency = concurrency;
                concurrency *= 2;
            }
            var finalConcurrency = maxConcurrency > 0 ? maxConcurrency : (req.Steps is { Count: > 0 } ? req.Steps[0] : 5);
            var result = BuildResult(proxy, req, allCollector, totalSw.ElapsedMilliseconds, finalConcurrency);
            result["steps"] = stepResults;
            result["maxConcurrency"] = maxConcurrency;
            return result;
        }
    }

    private async Task<JsonObject> RunOneStep(HttpClient http, StressTestRequest req, Collector allCollector, int concurrency, int durationMs, CancellationToken ct, Func<JsonObject, Task> onProgress)
    {
        var stepCollector = new Collector();
        var startMs = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        using var progressCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        var progressTask = Task.Run(async () =>
        {
            while (!progressCts.IsCancellationRequested)
            {
                try { await Task.Delay(1000, progressCts.Token); } catch { break; }
                await onProgress(Snapshot(stepCollector, 0, concurrency, startMs));
            }
        });
        await RunForDuration(durationMs, concurrency, () => DoRequest(http, req, stepCollector, ct), ct);
        progressCts.Cancel();
        try { await progressTask; } catch { }
        allCollector.Merge(stepCollector);
        return BuildStepResult(stepCollector, durationMs, concurrency);
    }

    // bandwidth 模式：下载 bandwidthUrl，测吞吐
    private async Task<JsonObject> RunBandwidthMode(BizProxy proxy, StressTestRequest req, CancellationToken ct, Func<JsonObject, Task> onProgress)
    {
        var c = new Collector();
        var sw = Stopwatch.StartNew();
        var timeout = Math.Max(req.TimeoutSec!.Value * 1000, 60000);
        long totalBytes = 0;
        long totalTimeMs = 0;
        var speeds = new List<double>();
        using var http = ProxyHttp.Create(proxy.Url, timeout);
        for (var i = 0; i < req.BandwidthSamples!.Value; i++)
        {
            if (ct.IsCancellationRequested) break;
            try
            {
                var dsw = Stopwatch.StartNew();
                var resp = await http.GetAsync(req.BandwidthUrl, HttpCompletionOption.ResponseHeadersRead, ct);
                var bytes = await resp.Content.ReadAsByteArrayAsync(ct);
                dsw.Stop();
                totalBytes += bytes.Length;
                totalTimeMs += dsw.ElapsedMilliseconds;
                c.RecordSuccess(dsw.ElapsedMilliseconds);
                if (dsw.ElapsedMilliseconds > 0) speeds.Add(bytes.Length * 8.0 / (dsw.ElapsedMilliseconds / 1000.0) / 1_000_000);
            }
            catch (Exception e) { c.RecordError(ClassifyError(e), 0); }
            await onProgress(new JsonObject { ["type"] = "progress", ["completed"] = i + 1, ["total"] = req.BandwidthSamples!.Value, ["elapsedMs"] = sw.ElapsedMilliseconds });
        }
        sw.Stop();
        var result = BuildResult(proxy, req, c, sw.ElapsedMilliseconds, 1);
        var avg = speeds.Count > 0 ? speeds.Average() : 0;
        var stdDev = speeds.Count > 0 ? Math.Sqrt(speeds.Sum(x => (x - avg) * (x - avg)) / speeds.Count) : 0;
        result["bandwidth"] = new JsonObject
        {
            ["downloadBytes"] = totalBytes,
            ["downloadTimeMs"] = totalTimeMs,
            ["speedBytesPerSec"] = totalTimeMs > 0 ? (long)Math.Round(totalBytes * 1000.0 / totalTimeMs) : 0,
            ["speedMbps"] = Round2(avg),
            ["samples"] = req.BandwidthSamples!.Value,
            ["speedMinMbps"] = speeds.Count > 0 ? Round2(speeds.Min()) : 0,
            ["speedMaxMbps"] = speeds.Count > 0 ? Round2(speeds.Max()) : 0,
            ["speedAvgMbps"] = Round2(avg),
            ["speedStdDevMbps"] = Round2(stdDev),
        };
        return result;
    }

    // socks_diag：best-effort（.NET 无法精确拆分 SOCKS 握手各阶段，note 注明）。
    // 实现连通性 + 出口 IP 轮转 + 长连接稳定性 + 复用对比；握手分阶段与 DNS 泄漏为近似/降级。
    private async Task<JsonObject> RunSocksDiagMode(BizProxy proxy, StressTestRequest req, CancellationToken ct, Func<JsonObject, Task> onProgress)
    {
        var scheme = proxy.Url.Split("://")[0].ToLowerInvariant();
        if (scheme is not ("socks5" or "socks5h" or "socks5+tls")) throw new ApiException("SOCKS 诊断仅支持 socks5/socks5h/socks5+tls 代理", 400);
        var sw = Stopwatch.StartNew();
        var samples = req.SocksSamples!.Value;

        var phases = new[] { "握手延迟拆分", "IP 轮转检测", "DNS 泄漏检测", "长连接稳定性", "连接复用测试" };
        async Task Report(int idx) { if (!ct.IsCancellationRequested) await onProgress(new JsonObject { ["type"] = "progress", ["completed"] = idx, ["total"] = 5, ["elapsedMs"] = sw.ElapsedMilliseconds, ["data"] = new JsonObject { ["phase"] = phases[idx - 1] } }); }

        // 1. 握手延迟（近似：整次 HEAD 总耗时；分阶段无法在 .NET 拆分 → 仅 totalMs/firstByteMs 有意义）
        await Report(1);
        var handshakeLatencies = new List<double>();
        for (var i = 0; i < samples && !ct.IsCancellationRequested; i++)
        {
            var hsw = Stopwatch.StartNew();
            try { using var http = ProxyHttp.Create(proxy.Url, 10_000); using var m = new HttpRequestMessage(HttpMethod.Head, "https://www.google.com"); await http.SendAsync(m, HttpCompletionOption.ResponseHeadersRead, ct); hsw.Stop(); handshakeLatencies.Add(hsw.ElapsedMilliseconds); }
            catch (Exception e) { Serilog.Log.ForContext<ProxyStressService>().Warning(e, "SOCKS 握手采样失败"); }
        }
        var hsAvg = handshakeLatencies.Count > 0 ? (int)handshakeLatencies.Average() : 0;
        var handshakeBreakdown = new JsonObject { ["tcpConnectMs"] = 0, ["socksHandshakeMs"] = 0, ["tlsHandshakeMs"] = 0, ["firstByteMs"] = hsAvg, ["totalMs"] = hsAvg, ["samples"] = handshakeLatencies.Count };

        // 2. IP 轮转
        await Report(2);
        var ips = new Dictionary<string, int>();
        for (var i = 0; i < samples * 2 && !ct.IsCancellationRequested; i++)
        {
            try
            {
                using var http = ProxyHttp.Create(proxy.Url, 8_000);
                var body = await http.GetStringAsync("http://ip-api.com/json/?fields=query", ct);
                var ip = JsonDocument.Parse(body).RootElement.TryGetProperty("query", out var q) ? q.GetString() : null;
                if (!string.IsNullOrEmpty(ip)) ips[ip] = ips.GetValueOrDefault(ip) + 1;
            }
            catch (Exception e) { Serilog.Log.ForContext<ProxyStressService>().Warning(e, "SOCKS 出口 IP 采样失败"); }
            await Task.Delay(200, ct).ContinueWith(_ => { });
        }
        var ipDist = new JsonObject();
        foreach (var kv in ips) ipDist[kv.Key] = kv.Value;
        var ipRotation = new JsonObject { ["uniqueIps"] = new JsonArray(ips.Keys.Select(k => (JsonNode)k!).ToArray()), ["ipCount"] = ips.Count, ["ipDist"] = ipDist, ["samples"] = samples * 2 };

        // 3. DNS 泄漏（降级：仅按 scheme 判定远程 DNS，不做实际隧道/解析探测，note 注明）
        await Report(3);
        var isRemoteDns = scheme is "socks5h" or "socks5+tls";
        var dnsLeak = new JsonObject
        {
            ["proxyScheme"] = scheme,
            ["tunnelReachable"] = ips.Count > 0,
            ["proxyDnsWorks"] = ips.Count > 0,
            ["localResolverIp"] = "",
            ["explanation"] = isRemoteDns ? "scheme 为远程 DNS（socks5h/socks5+tls），域名在代理端解析，无本地 DNS 泄漏（C# 降级判定，未实测）" : "scheme 为 socks5，.NET 默认按主机名转发由代理解析；精确 DNS 泄漏检测 C# 未实现",
        };

        // 4. 长连接稳定性
        await Report(4);
        var keepAliveSec = req.KeepAliveSec!.Value;
        var disconnected = false;
        long disconnectAtMs = 0;
        var sent = 0;
        var okCount = 0;
        string? kaError = null;
        var kaSw = Stopwatch.StartNew();
        try
        {
            using var http = ProxyHttp.Create(proxy.Url, 10_000);
            while (kaSw.Elapsed.TotalSeconds < keepAliveSec && !ct.IsCancellationRequested)
            {
                sent++;
                try { using var m = new HttpRequestMessage(HttpMethod.Head, "https://www.google.com"); var r = await http.SendAsync(m, HttpCompletionOption.ResponseHeadersRead, ct); if ((int)r.StatusCode is >= 200 and < 400) okCount++; }
                catch (Exception e) { disconnected = true; disconnectAtMs = kaSw.ElapsedMilliseconds; kaError = e.Message; break; }
                await Task.Delay(3000, ct).ContinueWith(_ => { });
            }
        }
        catch (Exception e) { disconnected = true; kaError = e.Message; }
        var keepAlive = new JsonObject { ["durationSec"] = keepAliveSec, ["disconnected"] = disconnected, ["disconnectAtMs"] = disconnectAtMs, ["requestsSent"] = sent, ["requestsOk"] = okCount, ["error"] = kaError };

        // 5. 复用测试（新建连接 vs 复用，近似：每次新 client = 新连接，复用同一 client）
        await Report(5);
        var newConnLatencies = new List<double>();
        var reuseLatencies = new List<double>();
        for (var i = 0; i < samples && !ct.IsCancellationRequested; i++)
        {
            var nsw = Stopwatch.StartNew();
            try { using var http = ProxyHttp.Create(proxy.Url, 10_000); using var m = new HttpRequestMessage(HttpMethod.Head, "https://www.google.com"); await http.SendAsync(m, HttpCompletionOption.ResponseHeadersRead, ct); nsw.Stop(); newConnLatencies.Add(nsw.ElapsedMilliseconds); }
            catch (Exception e) { Serilog.Log.ForContext<ProxyStressService>().Warning(e, "SOCKS 新建连接采样失败"); }
        }
        using (var reuseHttp = ProxyHttp.Create(proxy.Url, 10_000))
        {
            for (var i = 0; i < samples && !ct.IsCancellationRequested; i++)
            {
                var rsw = Stopwatch.StartNew();
                try { using var m = new HttpRequestMessage(HttpMethod.Head, "https://www.google.com"); await reuseHttp.SendAsync(m, HttpCompletionOption.ResponseHeadersRead, ct); rsw.Stop(); reuseLatencies.Add(rsw.ElapsedMilliseconds); }
                catch (Exception e) { Serilog.Log.ForContext<ProxyStressService>().Warning(e, "SOCKS 连接复用采样失败"); }
            }
        }
        var newConnAvg = newConnLatencies.Count > 0 ? newConnLatencies.Average() : 0;
        var reuseAvg = reuseLatencies.Count > 0 ? reuseLatencies.Average() : 0;
        var reuseTest = new JsonObject
        {
            ["newConnAvgMs"] = (int)newConnAvg,
            ["reuseAvgMs"] = (int)reuseAvg,
            ["speedupPercent"] = newConnAvg > 0 && reuseAvg > 0 ? Round2((newConnAvg - reuseAvg) / newConnAvg * 100) : 0,
            ["samples"] = samples,
        };

        sw.Stop();
        var result = BuildResult(proxy, req, new Collector(), sw.ElapsedMilliseconds, 1);
        result["socksDiag"] = new JsonObject
        {
            ["handshakeBreakdown"] = handshakeBreakdown,
            ["ipRotation"] = ipRotation,
            ["dnsLeak"] = dnsLeak,
            ["keepAlive"] = keepAlive,
            ["reuseTest"] = reuseTest,
        };
        return result;
    }

    // 并发原语：请求数模式（共享计数器）
    private static async Task RunConcurrent(int count, int concurrency, Func<Task> fn, CancellationToken ct)
    {
        var completed = 0;
        async Task Worker()
        {
            while (Interlocked.Increment(ref completed) <= count && !ct.IsCancellationRequested) await fn();
        }
        await Task.WhenAll(Enumerable.Range(0, Math.Min(concurrency, count)).Select(_ => Worker()));
    }

    // 并发原语：时长模式
    private static async Task RunForDuration(int durationMs, int concurrency, Func<Task> fn, CancellationToken ct)
    {
        var deadline = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() + durationMs;
        async Task Worker()
        {
            while (DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() < deadline && !ct.IsCancellationRequested) await fn();
        }
        await Task.WhenAll(Enumerable.Range(0, concurrency).Select(_ => Worker()));
    }

    // 优雅停机：终止本地任务
    public void Dispose()
    {
        try { _stopSub?.UnsubscribeAll(); } catch (Exception e) { Serilog.Log.ForContext<ProxyStressService>().Warning(e, "退订压测停止信号失败"); }
        lock (_lock)
        {
            foreach (var (taskId, t) in _local)
            {
                t.ShutdownStopped = true;
                t.Cts.Cancel();
                t.RenewTimer?.Dispose();
                try
                {
                    var key = ProxyStressKeys.Task(taskId);
                    Redis.HashSet(key, new HashEntry[] { new("status", "stopped"), new("error", "服务器正在重启，任务被终止") });
                    Redis.KeyExpire(key, TimeSpan.FromSeconds(ProxyStressKeyTtl.TaskSeconds));
                    Redis.Publish(RedisChannel.Literal(ProxyStressKeys.ProgressChannel(taskId)), new JsonObject { ["type"] = "stopped", ["data"] = new JsonObject { ["error"] = "服务器正在重启，任务被终止" } }.ToJsonString());
                    Redis.StringDecrement(ProxyStressKeys.ActiveCount);
                    Redis.SetRemove(ProxyStressKeys.TenantTasks(t.TenantId), taskId);
                }
                catch (Exception e) { Serilog.Log.ForContext<ProxyStressService>().Warning(e, "压测任务停机清理失败"); }
            }
            _local.Clear();
        }
    }
}
