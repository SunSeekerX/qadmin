using System.Diagnostics;
using System.Net;
using System.Text.Json;
using SqlSugar;
using StackExchange.Redis;
using QAdmin.Common;
using QAdmin.Infrastructure.Redis;
using QAdmin.Infrastructure.Tenant;
using QAdmin.Modules.System;

namespace QAdmin.Modules.Biz;

// 代理健康检查 / 质量检测 / 历史。权威：NestJS proxy_health.service.ts。
// 探测方式：HttpClient + WebProxy 走代理请求目标 URL 测可达/延迟。
//   - http/https/socks5/socks5h 代理：.NET SocketsHttpHandler 原生支持（socks5h=远程 DNS，SOCKS5 默认即传主机名）。
//   - socks5+tls（先与代理建 TLS 再 SOCKS）：.NET 不原生支持，降级为按 socks5 处理（note）。
// 健康检查配置 / 历史存储均与 NestJS 同 key、同结构（跨后端可共读）。
public sealed class ProxyHealthService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;
    private readonly ProxyService _proxySvc;
    private readonly ProxyStatsBuffer _statsBuffer;

    private const string HealthCheckUrl = "https://www.google.com";
    private const int HealthCheckTimeoutMs = 10_000;
    private const int Concurrency = 10;
    private const string HealthConfigKey = "health_check";

    public ProxyHealthService(ISqlSugarClient db, IConnectionMultiplexer mux, ProxyService proxySvc, ProxyStatsBuffer statsBuffer)
    {
        _db = db;
        _mux = mux;
        _proxySvc = proxySvc;
        _statsBuffer = statsBuffer;
    }

    private IDatabase Redis => _mux.GetDatabase();

    // ========== 配置 ==========

    // { cronEnabled }，存 biz_proxy_config config_key=health_check。缺省 cronEnabled=true。
    public async Task<object> GetConfigAsync()
    {
        var cronEnabled = await GetCronEnabledAsync();
        return new { cronEnabled };
    }

    public async Task<bool> GetCronEnabledAsync()
    {
        var tenantId = ProxyTenant.Id;
        var row = await _db.Queryable<BizProxyConfig>().Where(t => t.ConfigKey == HealthConfigKey && t.TenantId == tenantId).FirstAsync();
        return CronEnabled(row);
    }

    private static bool CronEnabled(BizProxyConfig? row)
    {
        if (row?.ConfigJson != null && row.ConfigJson.TryGetValue("cronEnabled", out var v))
        {
            if (v is bool b) return b;
            if (v is JsonElement je && je.ValueKind is JsonValueKind.True or JsonValueKind.False) return je.GetBoolean();
        }
        return true;
    }

    public async Task<object> UpdateConfigAsync(ReqUpdateHealthCheckConfig dto)
    {
        var tenantId = ProxyTenant.Id;
        var now = TimeUtil.NowUtc;
        var row = await _db.Queryable<BizProxyConfig>().Where(t => t.ConfigKey == HealthConfigKey && t.TenantId == tenantId).FirstAsync();
        var current = await GetCronEnabledAsync();
        var cronEnabled = dto.CronEnabled ?? current;
        var json = new Dictionary<string, object> { ["cronEnabled"] = cronEnabled };
        if (row != null)
        {
            row.ConfigJson = json;
            row.UpdateTime = now;
            await _db.Updateable(row).PageSize(1).EnableQueryFilter().ExecuteCommandAsync();
        }
        else
        {
            await _db.Insertable(new BizProxyConfig
            {
                TenantId = tenantId,
                ConfigKey = HealthConfigKey, ConfigValue = "", Description = "健康检查配置", ConfigJson = json,
                CreateTime = now, UpdateTime = now,
            }).ExecuteCommandAsync();
        }
        await _proxySvc.PublishConfigChangedAsync();
        return new { cronEnabled };
    }

    // ========== 健康检查 ==========

    // 全量检查（带分布式锁防重复）。BackgroundService cron 与手动触发共用。返回是否抢到锁并执行。
    public async Task<bool> TryCheckAllAsync(string tokenSuffix, bool cronOnly = false)
    {
        var proxies = await GetEnabledProxiesAsync();
        if (cronOnly)
        {
            var configs = await _db.Queryable<BizProxyConfig>().Where(t => t.ConfigKey == HealthConfigKey).ToListAsync();
            var disabled = configs.Where(c => !CronEnabled(c)).Select(c => c.TenantId).ToHashSet();
            proxies = proxies.Where(p => !disabled.Contains(TenantContext.Enabled ? p.TenantId : 0)).ToList();
        }
        var estimatedMs = (int)Math.Ceiling((double)proxies.Count / Concurrency) * HealthCheckTimeoutMs + 10_000;
        var lockTtlMs = Math.Max(estimatedMs, 30_000);
        var token = $"csharp_{Environment.ProcessId}:{tokenSuffix}:{DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()}";
        var ok = await Redis.StringSetAsync(ProxyKeys.HealthCheckLock, token, TimeSpan.FromMilliseconds(lockTtlMs), When.NotExists);
        if (!ok) return false;
        try
        {
            await CheckAllProxiesAsync(proxies);
            return true;
        }
        finally
        {
            const string release = "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('del',KEYS[1]) else return 0 end";
            try { await Redis.ScriptEvaluateAsync(release, new RedisKey[] { ProxyKeys.HealthCheckLock }, new RedisValue[] { token }); }
            catch (Exception e) { Serilog.Log.ForContext<ProxyHealthService>().Warning(e, "释放健康检查锁失败"); }
        }
    }

    public Task<bool> TryManualCheckAllAsync() => TryCheckAllAsync("manual");

    public async Task<bool> TryCronCheckAllAsync()
    {
        bool ran = false;
        await TenantContext.RunIgnoreAsync(async () => { ran = await TryCheckAllAsync("cron", true); });
        return ran;
    }

    private async Task<List<BizProxy>> GetEnabledProxiesAsync() =>
        await _db.Queryable<BizProxy>().Where(t => t.Status == ProxyStatus.Enabled).ToListAsync();

    private async Task CheckAllProxiesAsync(List<BizProxy> proxies)
    {
        if (proxies.Count == 0) return;
        await RunConcurrentAsync(proxies, async proxy =>
        {
            await TenantContext.RunWithTenantAsync(TenantContext.Enabled ? proxy.TenantId : 0, async () =>
            {
                var result = await CheckProxyAsync(proxy);
                await OnHealthChangedAsync(proxy.Id, result.Healthy);
                try { await RecordHealthCheckAsync(proxy.Id, result); }
                catch (Exception e) { Serilog.Log.ForContext<ProxyHealthService>().Warning(e, "记录健康检查历史失败"); }
            });
            return 0;
        }, Concurrency);
    }

    // 单代理健康检查（HEAD HealthCheckUrl，2xx/3xx 算健康）
    public async Task<HealthCheckResult> CheckProxyAsync(BizProxy proxy)
    {
        var requestCtx = new { url = HealthCheckUrl, method = "HEAD", proxy = proxy.Url };
        var sw = Stopwatch.StartNew();
        try
        {
            using var http = ProxyHttp.Create(proxy.Url, HealthCheckTimeoutMs);
            using var req = new HttpRequestMessage(HttpMethod.Head, HealthCheckUrl);
            var resp = await http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead);
            sw.Stop();
            var code = (int)resp.StatusCode;
            var healthy = code >= 200 && code < 400;
            // CH 请求日志（ctx=health_check，successIsTransport=true：探测结果即对代理自身的裁决）
            // 对齐 NestJS proxy_health.service.ts recordResult(..., classifyProxyErrorFromStatus(code), true)
            _statsBuffer.RecordRequestLog(proxy.TenantId, proxy.Id, HealthConfigKey, healthy, (int)sw.ElapsedMilliseconds, healthy ? null : ClassifyErrorFromStatus(code));
            return new HealthCheckResult { Healthy = healthy, LatencyMs = (int)sw.ElapsedMilliseconds, StatusCode = code, Request = requestCtx };
        }
        catch (Exception e)
        {
            sw.Stop();
            Serilog.Log.ForContext<ProxyHealthService>().Warning(e, "代理健康检查请求失败");
            // 收不到响应：传输失败，按异常归类 error_type（对齐 NestJS classifyProxyError(undefined, error)）
            _statsBuffer.RecordRequestLog(proxy.TenantId, proxy.Id, HealthConfigKey, false, (int)sw.ElapsedMilliseconds, ClassifyError(e));
            return new HealthCheckResult { Healthy = false, LatencyMs = (int)sw.ElapsedMilliseconds, Error = e.Message, Request = requestCtx };
        }
    }

    // 错误分类（对齐 NestJS proxy_pool_utils.ts classifyProxyErrorFromStatus）
    private static string ClassifyErrorFromStatus(int statusCode)
    {
        if (statusCode == 0) return "connect";
        if (statusCode == 429) return "429";
        if (statusCode >= 500) return "5xx";
        if (statusCode is 408 or 504) return "timeout";
        return "other";
    }

    // 无状态码时按异常归类（对齐 NestJS classifyProxyError(undefined, error)）：超时→timeout，连接失败→connect，其余→other
    private static string ClassifyError(Exception e)
    {
        if (e is TaskCanceledException or TimeoutException) return "timeout";
        var msg = e.Message.ToLowerInvariant();
        if (msg.Contains("timeout") || msg.Contains("timed out")) return "timeout";
        if (e is HttpRequestException && e.InnerException is global::System.Net.Sockets.SocketException) return "connect";
        if (msg.Contains("connect") || msg.Contains("refused") || msg.Contains("reset")) return "connect";
        return "other";
    }

    public async Task<HealthCheckResult> CheckProxyByIdAsync(int proxyId)
    {
        var proxy = await _db.Queryable<BizProxy>().InSingleAsync(proxyId);
        if (proxy == null) throw BizErrors.BizError("NOT_FOUND");
        var result = await CheckProxyAsync(proxy);
        await OnHealthChangedAsync(proxyId, result.Healthy);
        await RecordHealthCheckAsync(proxyId, result);
        return result;
    }

    // 批量检查 URL（不需先创建代理），HEAD HealthCheckUrl 走该 URL 代理
    public async Task<List<object>> CheckProxyUrlsAsync(List<string> urls)
    {
        var results = await RunConcurrentAsync(urls, async url =>
        {
            var sw = Stopwatch.StartNew();
            try
            {
                using var http = ProxyHttp.Create(url, HealthCheckTimeoutMs);
                using var req = new HttpRequestMessage(HttpMethod.Head, HealthCheckUrl);
                var resp = await http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead);
                sw.Stop();
                var code = (int)resp.StatusCode;
                return (object)new { url, healthy = code >= 200 && code < 400, latencyMs = (int)sw.ElapsedMilliseconds };
            }
            catch (Exception e)
            {
                sw.Stop();
                Serilog.Log.ForContext<ProxyHealthService>().Warning(e, "代理 URL 检查请求失败");
                return (object)new { url, healthy = false, latencyMs = (int)sw.ElapsedMilliseconds, error = e.Message };
            }
        }, Concurrency);
        return results;
    }

    // 健康状态变更 → 更新 DB（连续失败 >=3 才标记不健康；恢复立即标记健康），同步 configs Hash + publish
    public async Task OnHealthChangedAsync(int proxyId, bool healthy)
    {
        var now = TimeUtil.NowUtc;
        var proxy = await _db.Queryable<BizProxy>().InSingleAsync(proxyId);
        if (proxy == null) return;
        if (healthy)
        {
            await _db.Updateable<BizProxy>().EnableQueryFilter()
                .SetColumns(t => new BizProxy { IsHealthy = 1, HealthCheckFailures = 0, LastHealthCheck = now, UpdateTime = now })
                .Where(t => t.Id == proxyId).ExecuteCommandAsync();
            if (proxy.IsHealthy != 1)
            {
                await SyncAndPublishAsync(proxyId);
            }
        }
        else
        {
            await _db.Updateable<BizProxy>().EnableQueryFilter()
                .SetColumns(t => new BizProxy { HealthCheckFailures = t.HealthCheckFailures + 1, LastHealthCheck = now, UpdateTime = now })
                .Where(t => t.Id == proxyId).ExecuteCommandAsync();
            var failures = await _db.Queryable<BizProxy>().Where(t => t.Id == proxyId).Select(t => t.HealthCheckFailures).FirstAsync();
            if (failures >= 3 && proxy.IsHealthy == 1)
            {
                await _db.Updateable<BizProxy>().EnableQueryFilter()
                    .SetColumns(t => new BizProxy { IsHealthy = 0, UpdateTime = now })
                    .Where(t => t.Id == proxyId).ExecuteCommandAsync();
                await SyncAndPublishAsync(proxyId);
            }
        }
    }

    private async Task SyncAndPublishAsync(int proxyId)
    {
        var p = await _db.Queryable<BizProxy>().InSingleAsync(proxyId);
        if (p == null) return;
        var groupIds = await _proxySvc.ReadProxyGroupIdsAsync(proxyId);
        var json = JsonSerializer.Serialize(ProxyService.BuildStaticConfig(p, groupIds), JsonConfig.Options);
        await Redis.HashSetAsync(ProxyKeys.Configs, proxyId.ToString(), json);
        await _proxySvc.PublishConfigChangedAsync();
    }

    // ========== 健康历史（Redis List，≤50 条，7 天 TTL） ==========

    public async Task RecordHealthCheckAsync(int proxyId, HealthCheckResult result)
    {
        var key = ProxyKeys.HealthHistory(proxyId);
        var entry = JsonSerializer.Serialize(new
        {
            time = DateTime.UtcNow.ToString("yyyy-MM-ddTHH:mm:ss.fffZ"),
            healthy = result.Healthy,
            latencyMs = result.LatencyMs,
            statusCode = result.StatusCode,
            error = result.Error,
            request = result.Request == null ? null : MaskRequest(result.Request),
        }, JsonConfig.Options);
        await Redis.ListLeftPushAsync(key, entry);
        await Redis.ListTrimAsync(key, 0, ProxyKeyLimits.HealthHistoryMax - 1);
        await Redis.KeyExpireAsync(key, TimeSpan.FromSeconds(ProxyKeyTtl.HealthHistorySeconds));
    }

    private static object MaskRequest(object req)
    {
        // req 是匿名 { url, method, proxy }，对 proxy 脱敏（去凭据）
        var json = JsonSerializer.SerializeToElement(req, JsonConfig.Options);
        var proxy = json.TryGetProperty("proxy", out var p) ? p.GetString() ?? "" : "";
        return new
        {
            url = json.TryGetProperty("url", out var u) ? u.GetString() : "",
            method = json.TryGetProperty("method", out var m) ? m.GetString() : "",
            proxy = MaskProxyUrl(proxy),
        };
    }

    public static string MaskProxyUrl(string url)
    {
        try
        {
            if (!Uri.TryCreate(url, UriKind.Absolute, out var u)) return url;
            if (string.IsNullOrEmpty(u.UserInfo)) return url;
            var builder = new UriBuilder(u) { UserName = "***", Password = "***" };
            return builder.Uri.ToString();
        }
        catch (Exception e) { Serilog.Log.ForContext<ProxyHealthService>().Warning(e, "代理 URL 脱敏失败"); return url; }
    }

    public async Task<List<JsonElement>> GetHealthHistoryAsync(int proxyId)
    {
        await _proxySvc.FindByIdAsync(proxyId);
        var list = await Redis.ListRangeAsync(ProxyKeys.HealthHistory(proxyId), 0, -1);
        var result = new List<JsonElement>();
        foreach (var item in list)
        {
            try
            {
                var el = JsonDocument.Parse((string)item!).RootElement.Clone();
                if (el.TryGetProperty("time", out _)) result.Add(el);
            }
            catch (Exception e) { Serilog.Log.ForContext<ProxyHealthService>().Warning(e, "解析健康历史失败"); }
        }
        return result;
    }

    public async Task ClearHealthHistoryAsync(int proxyId)
    {
        await _proxySvc.FindByIdAsync(proxyId);
        await Redis.KeyDeleteAsync(ProxyKeys.HealthHistory(proxyId));
    }

    // ========== 质量检测 ==========

    public async Task<object> CheckProxyQualityAsync(int proxyId)
    {
        var proxy = await _db.Queryable<BizProxy>().InSingleAsync(proxyId);
        if (proxy == null) throw BizErrors.BizError("NOT_FOUND");

        var items = new List<QualityItem>();
        var exitIp = "";
        var exitRegion = "";
        var baseLatencyMs = 0;

        // 1. 基础连通性（取出口 IP）
        var baseItem = await CheckQualityTargetAsync("base_connectivity", async () =>
        {
            var sw = Stopwatch.StartNew();
            try
            {
                using var http = ProxyHttp.Create(proxy.Url, 8_000);
                var res = await http.GetAsync("http://ip-api.com/json/?fields=query,country,regionName");
                sw.Stop();
                var code = (int)res.StatusCode;
                var body = res.IsSuccessStatusCode ? await res.Content.ReadAsStringAsync() : null;
                if (code == 200 && body != null)
                {
                    var doc = JsonDocument.Parse(body).RootElement;
                    var query = doc.TryGetProperty("query", out var q) ? q.GetString() : null;
                    if (!string.IsNullOrEmpty(query))
                    {
                        exitIp = query;
                        var country = doc.TryGetProperty("country", out var c) ? c.GetString() : null;
                        var region = doc.TryGetProperty("regionName", out var r) ? r.GetString() : null;
                        exitRegion = string.Join(" / ", new[] { country, region }.Where(s => !string.IsNullOrEmpty(s)));
                        baseLatencyMs = (int)sw.ElapsedMilliseconds;
                        return new QualityItemBody("pass", 200, (int)sw.ElapsedMilliseconds, $"出口 IP: {exitIp}");
                    }
                }
                return new QualityItemBody("fail", code, (int)sw.ElapsedMilliseconds, $"意外状态码 {code}");
            }
            catch (Exception e)
            {
                Serilog.Log.ForContext<ProxyHealthService>().Warning(e, "出口 IP 检测失败, 回退 httpbin");
                // fallback httpbin
                var sw2 = Stopwatch.StartNew();
                using var http2 = ProxyHttp.Create(proxy.Url, 8_000);
                var res2 = await http2.GetAsync("https://httpbin.org/ip");
                sw2.Stop();
                var code2 = (int)res2.StatusCode;
                var body2 = res2.IsSuccessStatusCode ? await res2.Content.ReadAsStringAsync() : null;
                if (code2 == 200 && body2 != null)
                {
                    var origin = JsonDocument.Parse(body2).RootElement.TryGetProperty("origin", out var o) ? o.GetString() : null;
                    if (!string.IsNullOrEmpty(origin))
                    {
                        exitIp = origin;
                        baseLatencyMs = (int)sw2.ElapsedMilliseconds;
                        return new QualityItemBody("pass", 200, (int)sw2.ElapsedMilliseconds, $"出口 IP: {exitIp} (httpbin)");
                    }
                }
                return new QualityItemBody("fail", code2, (int)sw2.ElapsedMilliseconds, "无法获取出口 IP");
            }
        });
        items.Add(baseItem);

        // 2-5. 上游并行
        var upstream = await Task.WhenAll(
            CheckQualityTargetAsync("openai", () => JudgeUpstreamAsync(proxy.Url, HttpMethod.Get, "https://api.openai.com/v1/models", null, new[] { 200, 401 })),
            CheckQualityTargetAsync("anthropic", () => JudgeUpstreamAsync(proxy.Url, HttpMethod.Get, "https://api.anthropic.com/v1/messages", null, new[] { 401, 405, 400 })),
            CheckQualityTargetAsync("gemini", () => JudgeUpstreamAsync(proxy.Url, HttpMethod.Get, "https://generativelanguage.googleapis.com/$discovery/rest", null, new[] { 200 })),
            CheckQualityTargetAsync("codex", () => JudgeUpstreamAsync(proxy.Url, HttpMethod.Post, "https://codex.openai.com/v1/responses", "{}", new[] { 401 }))
        );
        items.AddRange(upstream);

        var score = 100;
        foreach (var item in items)
        {
            if (item.Status == "warn") score -= 10;
            if (item.Status == "fail") score -= 22;
        }
        score = Math.Max(0, score);
        var grade = score >= 90 ? "A" : score >= 75 ? "B" : score >= 60 ? "C" : score >= 40 ? "D" : "F";
        var pass = items.Count(i => i.Status == "pass");
        var warn = items.Count(i => i.Status == "warn");
        var fail = items.Count(i => i.Status == "fail");

        return new
        {
            proxyId,
            score,
            grade,
            summary = $"通过 {pass} 项，告警 {warn} 项，失败 {fail} 项",
            exitIp,
            exitRegion,
            baseLatencyMs,
            checkedAt = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds(),
            items = items.Select(i => new { target = i.Target, status = i.Status, httpStatus = i.HttpStatus, latencyMs = i.LatencyMs, message = i.Message }).ToList(),
        };
    }

    private static async Task<QualityItem> CheckQualityTargetAsync(string target, Func<Task<QualityItemBody>> fn)
    {
        var sw = Stopwatch.StartNew();
        try
        {
            var body = await fn();
            return new QualityItem(target, body.Status, body.HttpStatus, body.LatencyMs, body.Message);
        }
        catch (Exception e)
        {
            sw.Stop();
            Serilog.Log.ForContext<ProxyHealthService>().Warning(e, "质量检测目标失败");
            var msg = e.Message.Length > 200 ? e.Message[..200] : e.Message;
            return new QualityItem(target, "fail", null, (int)sw.ElapsedMilliseconds, msg);
        }
    }

    private static async Task<QualityItemBody> JudgeUpstreamAsync(string proxyUrl, HttpMethod method, string url, string? body, int[] allowed)
    {
        var sw = Stopwatch.StartNew();
        using var http = ProxyHttp.Create(proxyUrl, 10_000);
        using var req = new HttpRequestMessage(method, url);
        if (body != null) req.Content = new StringContent(body, global::System.Text.Encoding.UTF8, new global::System.Net.Http.Headers.MediaTypeHeaderValue("application/json"));
        var res = await http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead);
        sw.Stop();
        var status = (int)res.StatusCode;
        var latency = (int)sw.ElapsedMilliseconds;
        if (status == 403) return new QualityItemBody("fail", status, latency, "IP 被封禁");
        if (status == 429) return new QualityItemBody("warn", status, latency, "被限流 (429)");
        if (allowed.Contains(status))
        {
            var ok = status is >= 200 and < 300;
            return new QualityItemBody(ok ? "pass" : "warn", status, latency, ok ? "正常" : $"可达 ({status})");
        }
        return new QualityItemBody("fail", status, latency, $"非预期状态码 {status}");
    }

    // 简单并发控制
    private static async Task<List<R>> RunConcurrentAsync<T, R>(List<T> items, Func<T, Task<R>> fn, int concurrency)
    {
        var results = new R[items.Count];
        var index = 0;
        async Task Worker()
        {
            while (true)
            {
                var i = Interlocked.Increment(ref index) - 1;
                if (i >= items.Count) break;
                results[i] = await fn(items[i]);
            }
        }
        var workers = Enumerable.Range(0, Math.Min(concurrency, Math.Max(items.Count, 1))).Select(_ => Worker());
        await Task.WhenAll(workers);
        return results.ToList();
    }
}

public sealed class HealthCheckResult
{
    public bool Healthy { get; set; }
    public int LatencyMs { get; set; }
    public int? StatusCode { get; set; }
    public string? Error { get; set; }
    public object? Request { get; set; }
}

internal sealed record QualityItem(string Target, string Status, int? HttpStatus, int LatencyMs, string Message);
internal sealed record QualityItemBody(string Status, int? HttpStatus, int LatencyMs, string Message);
