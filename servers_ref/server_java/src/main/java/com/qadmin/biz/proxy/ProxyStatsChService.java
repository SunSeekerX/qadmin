package com.qadmin.biz.proxy;

import java.time.Instant;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.shared.ClickHouseService;
import org.springframework.stereotype.Service;

// 代理 ClickHouse 统计服务（对齐 NestJS proxy_stats_ch.service.ts + Go proxy_stats_ch_service.go）
// [人工决策-2026-06-20 17:26:57] CH 弱依赖：接入共享 ClickHouseService（HTTP），CH 可用时走真查询/写入，
//   不可用时 ClickHouseService 抛 ClickHouseUnavailableException → 查询侧经 GlobalExceptionHandler 映射 HTTP 503，
//   对齐 NestJS"CH 不可用→503，前端 returnErrorBody 识别 code=503 显示统计服务不可用"语义。
// 写入侧（insertRequestLogs/insertSwitchLogs）由 ProxyPoolService 的 ring buffer 定时 flush 调用，CH 不可用时抛出由调用方回填。
@Service
public class ProxyStatsChService {

  // event_time 列 DateTime（秒粒度），UTC 墙钟字符串，对齐 NestJS new Date(t).toISOString() 截到秒
  private static final DateTimeFormatter CH_DATETIME =
      DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss").withZone(ZoneOffset.UTC);

  private final ClickHouseService clickhouse;
  private final ObjectMapper mapper;
  private final ProxyTenant tenant;

  public ProxyStatsChService(ClickHouseService clickhouse, ObjectMapper mapper, ProxyTenant tenant) {
    this.clickhouse = clickhouse;
    this.mapper = mapper;
    this.tenant = tenant;
  }

  private List<Map<String, Object>> query(String sql) { return query(sql, Map.of()); }

  private List<Map<String, Object>> query(String sql, Map<String, Object> params) {
    return clickhouse.query(sql.replace("WHERE ", "WHERE " + tenant.statsPredicate() + " AND "), params);
  }

  // ========== 写入侧条目（短字段名，对齐 NestJS ProxyRequestLogEntry / ProxySwitchLogEntry）==========

  public static final class RequestLogEntry {
    public final int tenantId;
    public final long t;       // timestamp ms
    public final int pid;      // proxy_id
    public final String ctx;   // context_key
    public final int ok;       // 1=success 0=fail
    public final long ms;      // latency_ms
    public final String et;    // error_type（ok=1 时写 'ok'）

    public RequestLogEntry(long t, int tenantId, int pid, String ctx, int ok, long ms, String et) {
      this.tenantId = tenantId;
      this.t = t; this.pid = pid; this.ctx = ctx; this.ok = ok; this.ms = ms; this.et = et;
    }
  }

  public static final class SwitchLogEntry {
    public int tenantId;
    public String eventTime;   // ISO-8601（DateTime64(3) best_effort 解析）
    public int proxyIdFrom;
    public int proxyIdTo;
    public String contextKey;
    public String switchSource;
    public int channelId;
    public int channelKeyId;
    public String reason;
    public String detail;
  }

  // ========== 写入 ==========

  // 批量写请求日志（CH HTTP INSERT ... FORMAT JSONEachRow）。CH 不可用时 ClickHouseService 抛出，由 flush 回填，不在此吞
  public void insertRequestLogs(List<RequestLogEntry> entries) {
    if (entries == null || entries.isEmpty()) return;
    StringBuilder sb = new StringBuilder();
    sb.append("INSERT INTO biz_proxy_request_log (tenant_id, event_time, proxy_id, context_key, success, latency_ms, error_type) FORMAT JSONEachRow\n");
    for (RequestLogEntry e : entries) {
      Map<String, Object> row = new LinkedHashMap<>();
      row.put("tenant_id", e.tenantId);
      row.put("event_time", CH_DATETIME.format(Instant.ofEpochMilli(e.t)));
      row.put("proxy_id", e.pid);
      row.put("context_key", e.ctx);
      row.put("success", e.ok);
      row.put("latency_ms", e.ms);
      row.put("error_type", e.ok == 1 ? "ok" : e.et);
      sb.append(toJson(row)).append('\n');
    }
    clickhouse.command(sb.toString());
  }

  // 批量写切换日志（CH HTTP INSERT ... FORMAT JSONEachRow）。CH 不可用时抛出，由 flush 回填
  public void insertSwitchLogs(List<SwitchLogEntry> entries) {
    if (entries == null || entries.isEmpty()) return;
    StringBuilder sb = new StringBuilder();
    sb.append("INSERT INTO biz_proxy_switch_log (tenant_id, event_time, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, channel_key_id, reason, detail) FORMAT JSONEachRow\n");
    for (SwitchLogEntry e : entries) {
      Map<String, Object> row = new LinkedHashMap<>();
      row.put("event_time", e.eventTime);
      row.put("tenant_id", e.tenantId);
      row.put("proxy_id_from", e.proxyIdFrom);
      row.put("proxy_id_to", e.proxyIdTo);
      row.put("context_key", e.contextKey);
      row.put("switch_source", e.switchSource);
      row.put("channel_id", e.channelId);
      row.put("channel_key_id", e.channelKeyId);
      row.put("reason", e.reason);
      row.put("detail", e.detail == null ? "" : e.detail);
      sb.append(toJson(row)).append('\n');
    }
    clickhouse.command(sb.toString());
  }

  // 行对象转 JSON 单行（ObjectMapper 转义字符串字段，防注入）
  private String toJson(Map<String, Object> row) {
    try {
      return mapper.writeValueAsString(row);
    } catch (Exception e) {
      throw new RuntimeException("序列化 CH 写入行失败", e);
    }
  }

  // CH 是否就绪（调用方可据此判断；查询本身不可用时会抛 503）
  public boolean enabled() {
    return clickhouse.isAvailable();
  }

  // 1h/6h/24h/7d/30d → INTERVAL 表达式
  private String resolveTimeRange(String timeRange) {
    if (timeRange == null) return "1 HOUR";
    switch (timeRange) {
      case "6h": return "6 HOUR";
      case "24h": return "24 HOUR";
      case "7d": return "7 DAY";
      case "30d": return "30 DAY";
      case "1h": return "1 HOUR";
      default: return "1 HOUR";
    }
  }

  // 1h/6h → 分钟, 24h → 5分钟, 7d/30d → 小时
  private String resolveTimeBucket(String timeRange) {
    if ("7d".equals(timeRange) || "30d".equals(timeRange)) return "toStartOfHour(event_time)";
    if ("24h".equals(timeRange)) return "toStartOfFiveMinutes(event_time)";
    return "toStartOfMinute(event_time)";
  }

  public Map<String, Object> queryDashboard(String timeRange) {
    String interval = resolveTimeRange(timeRange);
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("errorStats", queryErrorStats(interval));
    result.put("latencyTrend", queryLatencyTrendGlobal(interval, timeRange));
    result.put("trafficDist", queryTrafficDist(interval));
    result.put("summary", querySummary(interval));
    return result;
  }

  private Map<String, Object> queryErrorStats(String interval) {
    List<Map<String, Object>> byProxy = query(
        "SELECT proxy_id, error_type, count() AS cnt FROM biz_proxy_request_log "
            + "WHERE event_time >= now() - INTERVAL " + interval + " AND success = 0 "
            + "GROUP BY proxy_id, error_type ORDER BY proxy_id");
    List<Map<String, Object>> byContext = query(
        "SELECT context_key, error_type, count() AS cnt FROM biz_proxy_request_log "
            + "WHERE event_time >= now() - INTERVAL " + interval + " AND success = 0 "
            + "GROUP BY context_key, error_type ORDER BY context_key");
    Map<String, Object> r = new LinkedHashMap<>();
    r.put("byProxy", byProxy);
    r.put("byContext", byContext);
    return r;
  }

  private List<Map<String, Object>> queryLatencyTrendGlobal(String interval, String timeRange) {
    String bucket = resolveTimeBucket(timeRange);
    return query(
        "SELECT " + bucket + " AS minute, avg(latency_ms) AS avg_latency, "
            + "quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, "
            + "count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log "
            + "WHERE event_time >= now() - INTERVAL " + interval + " GROUP BY minute ORDER BY minute");
  }

  public List<Map<String, Object>> queryLatencyTrend(Integer proxyId, String timeRange, String contextKey) {
    String interval = resolveTimeRange(timeRange);
    String bucket = resolveTimeBucket(timeRange);
    Map<String, Object> params = new LinkedHashMap<>();
    params.put("proxyId", proxyId == null ? 0 : proxyId);
    String ctxFilter = "";
    if (contextKey != null && !contextKey.isEmpty()) {
      ctxFilter = "AND context_key = {contextKey:String}";
      params.put("contextKey", contextKey);
    }
    return query(
        "SELECT " + bucket + " AS minute, avg(latency_ms) AS avg_latency, "
            + "quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, "
            + "count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log "
            + "WHERE proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL " + interval + " " + ctxFilter
            + " GROUP BY minute ORDER BY minute",
        params);
  }

  private List<Map<String, Object>> queryTrafficDist(String interval) {
    return query(
        "SELECT proxy_id, count() AS requests FROM biz_proxy_request_log "
            + "WHERE event_time >= now() - INTERVAL " + interval + " GROUP BY proxy_id ORDER BY requests DESC");
  }

  private Map<String, Object> querySummary(String interval) {
    List<Map<String, Object>> rows = query(
        "SELECT count() AS total, countIf(success = 1) AS success, avg(latency_ms) AS avg_latency "
            + "FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL " + interval);
    if (rows.isEmpty()) {
      Map<String, Object> empty = new LinkedHashMap<>();
      empty.put("total", "0");
      empty.put("success", "0");
      empty.put("avg_latency", "0");
      return empty;
    }
    return rows.get(0);
  }

  public List<Map<String, Object>> queryContextHistory(Integer proxyId, String timeRange) {
    String interval = resolveTimeRange(timeRange);
    Map<String, Object> params = new LinkedHashMap<>();
    params.put("proxyId", proxyId == null ? 0 : proxyId);
    return query(
        "SELECT context_key, count() AS requests, countIf(success = 1) / count() AS success_rate, "
            + "avg(latency_ms) AS avg_latency, countIf(success = 0) AS errors FROM biz_proxy_request_log "
            + "WHERE proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL " + interval + " GROUP BY context_key",
        params);
  }

  public Map<String, Object> querySwitchLogs(Integer proxyId, String switchSource, String contextKey, int pageSize, int pageNum) {
    int limit = pageSize > 0 ? pageSize : 50;
    int offset = pageNum > 0 ? (pageNum - 1) * limit : 0;

    List<String> conditions = new ArrayList<>();
    conditions.add("1 = 1");
    Map<String, Object> params = new LinkedHashMap<>();
    params.put("limit", limit);
    params.put("offset", offset);
    if (proxyId != null && proxyId > 0) {
      conditions.add("(proxy_id_from = {proxyId:UInt32} OR proxy_id_to = {proxyId:UInt32})");
      params.put("proxyId", proxyId);
    }
    if (switchSource != null && !switchSource.isEmpty()) {
      conditions.add("switch_source = {switchSource:String}");
      params.put("switchSource", switchSource);
    }
    if (contextKey != null && !contextKey.isEmpty()) {
      conditions.add("context_key = {contextKey:String}");
      params.put("contextKey", contextKey);
    }
    String where = String.join(" AND ", conditions);

    List<Map<String, Object>> rows = query(
        "SELECT event_time, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, "
            + "channel_key_id, reason, detail FROM biz_proxy_switch_log WHERE " + where
            + " ORDER BY event_time DESC LIMIT {limit:UInt32} OFFSET {offset:UInt32}",
        params);
    List<Map<String, Object>> countRows = query(
        "SELECT count() AS cnt FROM biz_proxy_switch_log WHERE " + where, params);

    long total = 0;
    if (!countRows.isEmpty()) {
      Object cnt = countRows.get(0).get("cnt");
      if (cnt instanceof Number n) total = n.longValue();
      else if (cnt != null) try { total = Long.parseLong(String.valueOf(cnt)); } catch (NumberFormatException ignore) {}
    }

    Map<String, Object> result = new LinkedHashMap<>();
    result.put("rows", rows);
    result.put("total", total);
    return result;
  }
}
