using System.Text.Json.Nodes;
using QAdmin.Infrastructure.ClickHouse;
using QAdmin.Infrastructure.Tenant;

namespace QAdmin.Modules.Biz;

// 代理 ClickHouse 统计。权威：NestJS proxy_stats_ch.service.ts。
// 走共享 ClickHouseClient（HTTP），CH 不可用时 client 抛 ClickHouseUnavailableException → filter 映射 HTTP 503。
// 写入（insertRequestLogs/insertSwitchLogs）+ 查询（dashboard/switch-logs/latency-trend/context-history）。
// 写入侧由 ProxyStatsBuffer 缓冲 + ProxyStatsFlushService 每 10s 批量落盘；本端请求日志主要来自 health_check 探测。
public sealed class ProxyStatsChService
{
    private readonly ClickHouseClient _ch;
    public ProxyStatsChService(ClickHouseClient ch) => _ch = ch;

    private Task<List<JsonObject>> QueryAsync(string sql, IReadOnlyDictionary<string, object?>? parameters = null)
    {
        if (!TenantContext.Enabled || TenantContext.IsIgnore) return _ch.QueryAsync(sql, parameters);
        var scoped = parameters == null ? new Dictionary<string, object?>() : new Dictionary<string, object?>(parameters);
        scoped["tenantId"] = ProxyTenant.Id;
        return _ch.QueryAsync(sql.Replace("WHERE ", "WHERE tenant_id = {tenantId:UInt32} AND ", StringComparison.Ordinal), scoped);
    }

    // ========== 写入 ==========

    // 请求级明细 → biz_proxy_request_log。行字段逐字对齐 NestJS proxy_stats_ch.service.ts insertRequestLogs。
    // event_time 格式化为 CH 基本格式 "yyyy-MM-dd HH:mm:ss"（UTC），error_type 按传输层口径：ok=1 记 'ok'。
    public Task InsertRequestLogsAsync(IReadOnlyList<ProxyRequestLogEntry> entries)
    {
        var rows = entries.Select(e => (IReadOnlyDictionary<string, object?>)new Dictionary<string, object?>
        {
            ["tenant_id"] = e.TenantId,
            ["event_time"] = DateTimeOffset.FromUnixTimeMilliseconds(e.T).UtcDateTime.ToString("yyyy-MM-dd HH:mm:ss"),
            ["proxy_id"] = e.Pid,
            ["context_key"] = e.Ctx,
            ["success"] = e.Ok,
            ["latency_ms"] = e.Ms,
            ["error_type"] = e.Ok == 1 ? "ok" : e.Et,
        }).ToList();
        return _ch.InsertAsync("biz_proxy_request_log", rows);
    }

    // 切换日志 → biz_proxy_switch_log。行字段逐字对齐 NestJS insertSwitchLogs。
    // event_time 为 DateTime64(3)，格式化为 "yyyy-MM-dd HH:mm:ss.fff"（UTC）。
    public Task InsertSwitchLogsAsync(IReadOnlyList<ProxySwitchLogEntry> entries)
    {
        var rows = entries.Select(e => (IReadOnlyDictionary<string, object?>)new Dictionary<string, object?>
        {
            ["tenant_id"] = e.TenantId,
            ["event_time"] = e.EventTime,
            ["proxy_id_from"] = e.ProxyIdFrom,
            ["proxy_id_to"] = e.ProxyIdTo,
            ["context_key"] = e.ContextKey,
            ["switch_source"] = e.SwitchSource,
            ["channel_id"] = e.ChannelId,
            ["channel_key_id"] = e.ChannelKeyId,
            ["reason"] = e.Reason,
            ["detail"] = e.Detail,
        }).ToList();
        return _ch.InsertAsync("biz_proxy_switch_log", rows);
    }

    private static string Str(JsonObject row, string key)
        => row.TryGetPropertyValue(key, out var v) && v != null ? v.ToString() : "";
    private static long Num(JsonObject row, string key)
        => long.TryParse(Str(row, key), out var n) ? n : 0;

    // 时间范围 → INTERVAL 片段
    private static string ResolveTimeRange(string timeRange) => timeRange switch
    {
        "1h" => "1 HOUR", "6h" => "6 HOUR", "24h" => "24 HOUR", "7d" => "7 DAY", "30d" => "30 DAY", _ => "1 HOUR",
    };

    // 1h/6h → 分钟, 24h → 5分钟, 7d/30d → 小时
    private static string ResolveTimeBucket(string timeRange)
    {
        if (timeRange is "7d" or "30d") return "toStartOfHour(event_time)";
        if (timeRange == "24h") return "toStartOfFiveMinutes(event_time)";
        return "toStartOfMinute(event_time)";
    }

    public async Task<object> QueryDashboardAsync(string timeRange)
    {
        var interval = ResolveTimeRange(timeRange);
        var errorStatsTask = QueryErrorStatsAsync(interval);
        var latencyTrendTask = QueryLatencyTrendGlobalAsync(interval, timeRange);
        var trafficDistTask = QueryTrafficDistAsync(interval);
        var summaryTask = QuerySummaryAsync(interval);
        await Task.WhenAll(errorStatsTask, latencyTrendTask, trafficDistTask, summaryTask);
        return new
        {
            errorStats = errorStatsTask.Result,
            latencyTrend = latencyTrendTask.Result,
            trafficDist = trafficDistTask.Result,
            summary = summaryTask.Result,
        };
    }

    private async Task<object> QueryErrorStatsAsync(string interval)
    {
        var byProxy = await QueryAsync(
            $"SELECT proxy_id, error_type, count() AS cnt FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL {interval} AND success = 0 GROUP BY proxy_id, error_type ORDER BY proxy_id");
        var byContext = await QueryAsync(
            $"SELECT context_key, error_type, count() AS cnt FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL {interval} AND success = 0 GROUP BY context_key, error_type ORDER BY context_key");
        return new { byProxy, byContext };
    }

    private Task<List<JsonObject>> QueryLatencyTrendGlobalAsync(string interval, string timeRange)
    {
        var bucket = ResolveTimeBucket(timeRange);
        return QueryAsync(
            $"SELECT {bucket} AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL {interval} GROUP BY minute ORDER BY minute");
    }

    public Task<List<JsonObject>> QueryLatencyTrendAsync(int proxyId, string timeRange, string? contextKey)
    {
        var interval = ResolveTimeRange(timeRange);
        var bucket = ResolveTimeBucket(timeRange);
        var ctxFilter = contextKey != null ? "AND context_key = {contextKey:String}" : "";
        var parameters = new Dictionary<string, object?> { ["proxyId"] = proxyId };
        if (contextKey != null) parameters["contextKey"] = contextKey;
        return QueryAsync(
            $"SELECT {bucket} AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE proxy_id = {{proxyId:UInt32}} AND event_time >= now() - INTERVAL {interval} {ctxFilter} GROUP BY minute ORDER BY minute",
            parameters);
    }

    private Task<List<JsonObject>> QueryTrafficDistAsync(string interval)
        => QueryAsync(
            $"SELECT proxy_id, count() AS requests FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL {interval} GROUP BY proxy_id ORDER BY requests DESC");

    private async Task<object> QuerySummaryAsync(string interval)
    {
        var rows = await QueryAsync(
            $"SELECT count() AS total, countIf(success = 1) AS success, avg(latency_ms) AS avg_latency FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL {interval}");
        if (rows.Count == 0) return new { total = "0", success = "0", avg_latency = "0" };
        var r = rows[0];
        return new { total = Str(r, "total"), success = Str(r, "success"), avg_latency = Str(r, "avg_latency") };
    }

    public Task<List<JsonObject>> QueryContextHistoryAsync(int proxyId, string timeRange)
    {
        var interval = ResolveTimeRange(timeRange);
        return QueryAsync(
            $"SELECT context_key, count() AS requests, countIf(success = 1) / count() AS success_rate, avg(latency_ms) AS avg_latency, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE proxy_id = {{proxyId:UInt32}} AND event_time >= now() - INTERVAL {interval} GROUP BY context_key",
            new Dictionary<string, object?> { ["proxyId"] = proxyId });
    }

    public async Task<object> QuerySwitchLogsAsync(ProxySwitchLogQuery dto)
    {
        var limit = dto.PageSize is > 0 ? dto.PageSize.Value : 20;
        var offset = (Math.Max(dto.PageNum ?? 1, 1) - 1) * limit;
        var conditions = new List<string> { "1 = 1" };
        var parameters = new Dictionary<string, object?> { ["limit"] = limit, ["offset"] = offset };
        if (dto.ProxyId is > 0) { conditions.Add("(proxy_id_from = {proxyId:UInt32} OR proxy_id_to = {proxyId:UInt32})"); parameters["proxyId"] = dto.ProxyId; }
        if (!string.IsNullOrEmpty(dto.SwitchSource)) { conditions.Add("switch_source = {switchSource:String}"); parameters["switchSource"] = dto.SwitchSource; }
        if (!string.IsNullOrEmpty(dto.ContextKey)) { conditions.Add("context_key = {contextKey:String}"); parameters["contextKey"] = dto.ContextKey; }
        var where = string.Join(" AND ", conditions);

        var rowsTask = QueryAsync(
            $"SELECT event_time, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, channel_key_id, reason, detail FROM biz_proxy_switch_log WHERE {where} ORDER BY event_time DESC LIMIT {{limit:UInt32}} OFFSET {{offset:UInt32}}",
            parameters);
        var countTask = QueryAsync($"SELECT count() AS cnt FROM biz_proxy_switch_log WHERE {where}", parameters);
        await Task.WhenAll(rowsTask, countTask);
        return new { rows = rowsTask.Result, total = countTask.Result.Count > 0 ? Num(countTask.Result[0], "cnt") : 0 };
    }
}
