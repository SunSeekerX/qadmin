using System.Collections.Concurrent;

namespace QAdmin.Modules.Biz;

// 请求日志 ring buffer 条目（短字段名，对齐 NestJS ProxyRequestLogEntry）
// t=timestamp ms, pid=proxy_id, ctx=context_key, ok=1成功/0失败, ms=latency_ms, et=error_type
public sealed record ProxyRequestLogEntry(long T, int Pid, string Ctx, byte Ok, int Ms, string Et, int TenantId);

// 切换日志条目（对齐 NestJS ProxySwitchLogEntry，eventTime 为 "yyyy-MM-dd HH:mm:ss.fff" UTC）
public sealed record ProxySwitchLogEntry(
    string EventTime, int ProxyIdFrom, int ProxyIdTo, string ContextKey,
    string SwitchSource, int ChannelId, int ChannelKeyId, string Reason, string Detail, int TenantId);

// 代理统计写入缓冲（单例，并发安全）。权威：NestJS proxy_pool.service.ts requestLogRing/switchLogBuffer。
// 本端无数据面转发，请求日志主要来自 health_check 探测（RecordRequestLog ctx="health_check"）；
// 切换日志留 API + buffer（本端不切换流量，预留跨后端一致）。ProxyStatsFlushService 每 10s 批量落 CH。
public sealed class ProxyStatsBuffer
{
    // 上限对齐 NestJS（REQUEST_LOG_RING_LIMIT=50000, SWITCH_LOG_BUFFER_LIMIT=5000），满则丢新（探测数据可丢）
    private const int RequestLogLimit = 50_000;
    private const int SwitchLogLimit = 5_000;

    private readonly ConcurrentQueue<ProxyRequestLogEntry> _requestLogs = new();
    private readonly ConcurrentQueue<ProxySwitchLogEntry> _switchLogs = new();
    private int _requestCount;
    private int _switchCount;

    // 记录一次请求结果（health_check 探测调用），满则丢弃（CH 仅分析、可丢）
    public void RecordRequestLog(int tenantId, int proxyId, string ctx, bool ok, int latencyMs, string? errorType)
    {
        if (Interlocked.Increment(ref _requestCount) > RequestLogLimit)
        {
            Interlocked.Decrement(ref _requestCount);
            return;
        }
        var et = ok ? "ok" : (string.IsNullOrEmpty(errorType) ? "other" : errorType);
        _requestLogs.Enqueue(new ProxyRequestLogEntry(DateTimeOffset.UtcNow.ToUnixTimeMilliseconds(), proxyId, ctx, (byte)(ok ? 1 : 0), latencyMs, et, tenantId));
    }

    // 记录一次代理切换（eventTime 由本方法补 UTC 当前时刻），满则丢弃
    public void RecordProxySwitch(int tenantId, int proxyIdFrom, int proxyIdTo, string contextKey, string switchSource, int channelId, int channelKeyId, string reason, string detail)
    {
        if (Interlocked.Increment(ref _switchCount) > SwitchLogLimit)
        {
            Interlocked.Decrement(ref _switchCount);
            return;
        }
        var eventTime = DateTime.UtcNow.ToString("yyyy-MM-dd HH:mm:ss.fff");
        _switchLogs.Enqueue(new ProxySwitchLogEntry(eventTime, proxyIdFrom, proxyIdTo, contextKey, switchSource, channelId, channelKeyId, reason, detail, tenantId));
    }

    // 取出当前所有请求日志（清空 buffer）。flush 用。
    public List<ProxyRequestLogEntry> DrainRequestLogs()
    {
        var list = new List<ProxyRequestLogEntry>();
        while (_requestLogs.TryDequeue(out var e)) list.Add(e);
        Interlocked.Add(ref _requestCount, -list.Count);
        return list;
    }

    public List<ProxySwitchLogEntry> DrainSwitchLogs()
    {
        var list = new List<ProxySwitchLogEntry>();
        while (_switchLogs.TryDequeue(out var e)) list.Add(e);
        Interlocked.Add(ref _switchCount, -list.Count);
        return list;
    }

    // 回填（flush 失败时把整批放回队头逻辑上不可行，统一重排到队尾，CH 仅分析、顺序不敏感），超上限丢弃
    public void RequeueRequestLogs(List<ProxyRequestLogEntry> batch)
    {
        foreach (var e in batch)
        {
            if (Interlocked.Increment(ref _requestCount) > RequestLogLimit) { Interlocked.Decrement(ref _requestCount); return; }
            _requestLogs.Enqueue(e);
        }
    }

    public void RequeueSwitchLogs(List<ProxySwitchLogEntry> batch)
    {
        foreach (var e in batch)
        {
            if (Interlocked.Increment(ref _switchCount) > SwitchLogLimit) { Interlocked.Decrement(ref _switchCount); return; }
            _switchLogs.Enqueue(e);
        }
    }
}
