package com.qadmin.modules.biz.proxy

import com.qadmin.shared.ClickHouseClient
import com.qadmin.common.TenantContext
import org.springframework.stereotype.Service
import java.time.Instant
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter

// 代理 ClickHouse 统计服务（对齐 NestJS proxy_stats_ch.service.ts 查询 + 写入部分）。
// 走共享 ClickHouseClient（HTTP 接口）真查/真写 CH。CH 不可用时 query() 抛 ClickHouseUnavailableException
// → GlobalExceptionHandler 映射 HTTP 503，前端 store 据 code!==200 标记"统计不可用"（不伪装空数据）。
// 写入侧（insertRequestLogs/insertSwitchLogs）由 ProxyPoolService 的 ring buffer + 10s flush 批量驱动，
// CH 不可用时 insert 抛异常，flush 捕获后回填 buffer 不丢（对齐 NestJS）。
@Service
class ProxyStatsChService(private val clickhouse: ClickHouseClient) {

    private fun query(sql: String, params: Map<String, Any?> = emptyMap()): List<Map<String, Any?>> {
        if (TenantContext.isIgnore()) return clickhouse.query(sql, params)
        return clickhouse.query(sql.replace("WHERE ", "WHERE tenant_id = {tenantId:UInt32} AND "),
            params + ("tenantId" to TenantContext.requireTenantId()))
    }

    // ========== 写入 ==========

    // request_log 行：event_time 由 t(ms) → UTC 墙钟 "yyyy-MM-dd HH:mm:ss"，error_type 成功时写 "ok"（逐字对齐 NestJS）
    fun insertRequestLogs(entries: List<ProxyRequestLogEntry>) {
        if (entries.isEmpty()) return
        val rows = entries.map { e ->
            linkedMapOf<String, Any?>(
                "tenant_id" to e.tid,
                "event_time" to formatEventTime(e.t),
                "proxy_id" to e.pid,
                "context_key" to e.ctx,
                "success" to e.ok,
                "latency_ms" to e.ms,
                "error_type" to if (e.ok == 1) "ok" else e.et,
            )
        }
        clickhouse.insert("biz_proxy_request_log", rows)
    }

    // switch_log 行：字段逐字对齐 NestJS（eventTime 调用方已格式化为 DateTime64(3) 墙钟字符串）
    fun insertSwitchLogs(entries: List<ProxySwitchLogEntry>) {
        if (entries.isEmpty()) return
        val rows = entries.map { e ->
            linkedMapOf<String, Any?>(
                "tenant_id" to e.tenantId,
                "event_time" to e.eventTime,
                "proxy_id_from" to e.proxyIdFrom,
                "proxy_id_to" to e.proxyIdTo,
                "context_key" to e.contextKey,
                "switch_source" to e.switchSource,
                "channel_id" to e.channelId,
                "channel_key_id" to e.channelKeyId,
                "reason" to e.reason,
                "detail" to e.detail,
            )
        }
        clickhouse.insert("biz_proxy_switch_log", rows)
    }

    // 毫秒时间戳 → UTC 墙钟字符串 "yyyy-MM-dd HH:mm:ss"（对齐 NestJS new Date(t).toISOString().slice(0,19)）
    private fun formatEventTime(t: Long): String =
        EVENT_TIME_FMT.format(Instant.ofEpochMilli(t).atZone(ZoneOffset.UTC))

    // ========== 查询 ==========

    // 前端 timeRange → CH INTERVAL 表达式
    private fun resolveTimeRange(timeRange: String): String = when (timeRange) {
        "1h" -> "1 HOUR"
        "6h" -> "6 HOUR"
        "24h" -> "24 HOUR"
        "7d" -> "7 DAY"
        "30d" -> "30 DAY"
        else -> "1 HOUR"
    }

    // 1h/6h → 分钟, 24h → 5分钟, 7d/30d → 小时
    private fun resolveTimeBucket(timeRange: String): String = when (timeRange) {
        "7d", "30d" -> "toStartOfHour(event_time)"
        "24h" -> "toStartOfFiveMinutes(event_time)"
        else -> "toStartOfMinute(event_time)"
    }

    fun queryDashboard(timeRange: String): Map<String, Any?> {
        val interval = resolveTimeRange(timeRange)
        return linkedMapOf(
            "errorStats" to queryErrorStats(interval),
            "latencyTrend" to queryLatencyTrendGlobal(interval, timeRange),
            "trafficDist" to queryTrafficDist(interval),
            "summary" to querySummary(interval),
        )
    }

    private fun queryErrorStats(interval: String): Map<String, Any?> {
        val byProxy = query(
            "SELECT proxy_id, error_type, count() AS cnt FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL $interval AND success = 0 GROUP BY proxy_id, error_type ORDER BY proxy_id",
        )
        val byContext = query(
            "SELECT context_key, error_type, count() AS cnt FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL $interval AND success = 0 GROUP BY context_key, error_type ORDER BY context_key",
        )
        return linkedMapOf("byProxy" to byProxy, "byContext" to byContext)
    }

    private fun queryLatencyTrendGlobal(interval: String, timeRange: String): List<Map<String, Any?>> {
        val bucket = resolveTimeBucket(timeRange)
        return query(
            "SELECT $bucket AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL $interval GROUP BY minute ORDER BY minute",
        )
    }

    fun queryLatencyTrend(proxyId: Int, timeRange: String, contextKey: String?): List<Map<String, Any?>> {
        val interval = resolveTimeRange(timeRange)
        val bucket = resolveTimeBucket(timeRange)
        val ctxFilter = if (contextKey != null) "AND context_key = {contextKey:String}" else ""
        val params = LinkedHashMap<String, Any?>()
        params["proxyId"] = proxyId
        if (contextKey != null) params["contextKey"] = contextKey
        return query(
            "SELECT $bucket AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL $interval $ctxFilter GROUP BY minute ORDER BY minute",
            params,
        )
    }

    private fun queryTrafficDist(interval: String): List<Map<String, Any?>> =
        query(
            "SELECT proxy_id, count() AS requests FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL $interval GROUP BY proxy_id ORDER BY requests DESC",
        )

    private fun querySummary(interval: String): Map<String, Any?> {
        val rows = query(
            "SELECT count() AS total, countIf(success = 1) AS success, avg(latency_ms) AS avg_latency FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL $interval",
        )
        return rows.firstOrNull() ?: linkedMapOf("total" to "0", "success" to "0", "avg_latency" to "0")
    }

    fun queryContextHistory(proxyId: Int, timeRange: String): List<Map<String, Any?>> {
        val interval = resolveTimeRange(timeRange)
        return query(
            "SELECT context_key, count() AS requests, countIf(success = 1) / count() AS success_rate, avg(latency_ms) AS avg_latency, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE proxy_id = {proxyId:UInt32} AND event_time >= now() - INTERVAL $interval GROUP BY context_key",
            mapOf("proxyId" to proxyId),
        )
    }

    fun querySwitchLogs(proxyId: Int?, switchSource: String?, contextKey: String?, limit: Int, offset: Int): Map<String, Any?> {
        val conditions = ArrayList<String>().apply { add("1 = 1") }
        val params = LinkedHashMap<String, Any?>()
        params["limit"] = limit
        params["offset"] = offset
        if (proxyId != null) { conditions.add("(proxy_id_from = {proxyId:UInt32} OR proxy_id_to = {proxyId:UInt32})"); params["proxyId"] = proxyId }
        if (switchSource != null) { conditions.add("switch_source = {switchSource:String}"); params["switchSource"] = switchSource }
        if (contextKey != null) { conditions.add("context_key = {contextKey:String}"); params["contextKey"] = contextKey }
        val where = conditions.joinToString(" AND ")

        val rows = query(
            "SELECT event_time, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, channel_key_id, reason, detail FROM biz_proxy_switch_log WHERE $where ORDER BY event_time DESC LIMIT {limit:UInt32} OFFSET {offset:UInt32}",
            params,
        )
        val countRows = query("SELECT count() AS cnt FROM biz_proxy_switch_log WHERE $where", params)
        val total = (countRows.firstOrNull()?.get("cnt"))?.toString()?.toLongOrNull() ?: 0L
        return linkedMapOf("rows" to rows, "total" to total)
    }

    companion object {
        private val EVENT_TIME_FMT: DateTimeFormatter = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss")
    }
}
