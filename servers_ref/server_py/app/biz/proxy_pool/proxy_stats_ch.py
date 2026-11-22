# 代理 ClickHouse 统计服务（对齐 NestJS ProxyStatsChService 查询端）
# 走共享 CH HTTP 客户端（app.infra.clickhouse）；CH 不可用时客户端抛 ClickHouseUnavailable → main 映射 503
# 前端消费形状（见 stats_tab.vue / proxies_tab.vue）：
#   dashboard: { errorStats:{byProxy,byContext}, latencyTrend:[], trafficDist:[], summary:{total,success,avg_latency} }
#   switchLogs: { rows:[], total }
#   latencyTrend / contextHistory: 数组
from datetime import datetime, timezone

from app.infra import clickhouse
from app.core import tenant_context

_TENANT_FILTER = "({tenantEnable:UInt8} = 0 OR tenant_id = {tenantId:UInt32})"


async def _query(sql: str, params: dict | None = None):
    enabled = tenant_context.is_enabled() and not tenant_context.is_ignore()
    return await clickhouse.query(sql, {**(params or {}), "tenantEnable": int(enabled), "tenantId": tenant_context.get_required_tenant_id() if enabled else 0})


# ========== 写入（对齐 NestJS ProxyStatsChService.insertRequestLogs/insertSwitchLogs）==========


# 请求日志行：entry 短字段 {t(ms),pid,ctx,ok,ms,et} -> CH biz_proxy_request_log 列
# event_time 由 ms 时间戳按 UTC 转 'YYYY-MM-DD HH:MM:SS'；error_type 成功时强制 'ok'（与 NestJS 一致）
async def insert_request_logs(entries: list[dict]) -> None:
    if not entries:
        return
    rows = [
        {
            "event_time": datetime.fromtimestamp(e["t"] / 1000, timezone.utc).strftime("%Y-%m-%d %H:%M:%S"),
            "tenant_id": e["tid"],
            "proxy_id": e["pid"],
            "context_key": e["ctx"],
            "success": e["ok"],
            "latency_ms": e["ms"],
            "error_type": "ok" if e["ok"] else e["et"],
        }
        for e in entries
    ]
    await clickhouse.insert("biz_proxy_request_log", rows)


# 切换日志行：record_proxy_switch 已填 eventTime（ISO 字符串）-> CH biz_proxy_switch_log 列
async def insert_switch_logs(entries: list[dict]) -> None:
    if not entries:
        return
    rows = [
        {
            "event_time": e["eventTime"],
            "tenant_id": e["tenantId"],
            "proxy_id_from": e["proxyIdFrom"],
            "proxy_id_to": e["proxyIdTo"],
            "context_key": e["contextKey"],
            "switch_source": e["switchSource"],
            "channel_id": e["channelId"],
            "channel_key_id": e["channelKeyId"],
            "reason": e["reason"],
            "detail": e["detail"],
        }
        for e in entries
    ]
    await clickhouse.insert("biz_proxy_switch_log", rows)


# 时间范围映射（对齐 NestJS resolveTimeRange）
def _resolve_time_range(time_range: str) -> str:
    return {"1h": "1 HOUR", "6h": "6 HOUR", "24h": "24 HOUR", "7d": "7 DAY", "30d": "30 DAY"}.get(time_range, "1 HOUR")


# 时间分桶：1h/6h → 分钟，24h → 5 分钟，7d/30d → 小时（对齐 NestJS resolveTimeBucket）
def _resolve_time_bucket(time_range: str) -> str:
    if time_range in ("7d", "30d"):
        return "toStartOfHour(event_time)"
    if time_range == "24h":
        return "toStartOfFiveMinutes(event_time)"
    return "toStartOfMinute(event_time)"


async def query_dashboard(time_range: str) -> dict:
    interval = _resolve_time_range(time_range)
    error_stats = await _query_error_stats(interval)
    latency_trend = await _query_latency_trend_global(interval, time_range)
    traffic_dist = await _query_traffic_dist(interval)
    summary = await _query_summary(interval)
    return {"errorStats": error_stats, "latencyTrend": latency_trend, "trafficDist": traffic_dist, "summary": summary}


async def _query_error_stats(interval: str) -> dict:
    by_proxy = await _query(
        f"SELECT proxy_id, error_type, count() AS cnt FROM biz_proxy_request_log WHERE {_TENANT_FILTER} AND event_time >= now() - INTERVAL {interval} AND success = 0 GROUP BY proxy_id, error_type ORDER BY proxy_id"
    )
    by_context = await _query(
        f"SELECT context_key, error_type, count() AS cnt FROM biz_proxy_request_log WHERE {_TENANT_FILTER} AND event_time >= now() - INTERVAL {interval} AND success = 0 GROUP BY context_key, error_type ORDER BY context_key"
    )
    return {"byProxy": by_proxy, "byContext": by_context}


async def _query_latency_trend_global(interval: str, time_range: str) -> list:
    bucket = _resolve_time_bucket(time_range)
    return await _query(
        f"SELECT {bucket} AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE {_TENANT_FILTER} AND event_time >= now() - INTERVAL {interval} GROUP BY minute ORDER BY minute"
    )


async def query_latency_trend(proxy_id: int, time_range: str, context_key: str | None) -> list:
    interval = _resolve_time_range(time_range)
    bucket = _resolve_time_bucket(time_range)
    ctx_filter = "AND context_key = {contextKey:String}" if context_key else ""
    params: dict = {"proxyId": proxy_id}
    if context_key:
        params["contextKey"] = context_key
    return await _query(
        f"SELECT {bucket} AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE {_TENANT_FILTER} AND proxy_id = {{proxyId:UInt32}} AND event_time >= now() - INTERVAL {interval} {ctx_filter} GROUP BY minute ORDER BY minute",
        params,
    )


async def _query_traffic_dist(interval: str) -> list:
    return await _query(
        f"SELECT proxy_id, count() AS requests FROM biz_proxy_request_log WHERE {_TENANT_FILTER} AND event_time >= now() - INTERVAL {interval} GROUP BY proxy_id ORDER BY requests DESC"
    )


async def _query_summary(interval: str) -> dict:
    rows = await _query(
        f"SELECT count() AS total, countIf(success = 1) AS success, avg(latency_ms) AS avg_latency FROM biz_proxy_request_log WHERE {_TENANT_FILTER} AND event_time >= now() - INTERVAL {interval}"
    )
    return rows[0] if rows else {"total": "0", "success": "0", "avg_latency": "0"}


async def query_context_history(proxy_id: int, time_range: str) -> list:
    interval = _resolve_time_range(time_range)
    return await _query(
        f"SELECT context_key, count() AS requests, countIf(success = 1) / count() AS success_rate, avg(latency_ms) AS avg_latency, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE {_TENANT_FILTER} AND proxy_id = {{proxyId:UInt32}} AND event_time >= now() - INTERVAL {interval} GROUP BY context_key",
        {"proxyId": proxy_id},
    )


async def query_switch_logs(params: dict) -> dict:
    conditions = [_TENANT_FILTER]
    query_params: dict = {"limit": params["limit"], "offset": params["offset"]}
    if params.get("proxyId"):
        conditions.append("(proxy_id_from = {proxyId:UInt32} OR proxy_id_to = {proxyId:UInt32})")
        query_params["proxyId"] = params["proxyId"]
    if params.get("switchSource"):
        conditions.append("switch_source = {switchSource:String}")
        query_params["switchSource"] = params["switchSource"]
    if params.get("contextKey"):
        conditions.append("context_key = {contextKey:String}")
        query_params["contextKey"] = params["contextKey"]
    where = " AND ".join(conditions)
    rows = await _query(
        f"SELECT event_time, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, channel_key_id, reason, detail FROM biz_proxy_switch_log WHERE {where} ORDER BY event_time DESC LIMIT {{limit:UInt32}} OFFSET {{offset:UInt32}}",
        query_params,
    )
    count_rows = await _query(f"SELECT count() AS cnt FROM biz_proxy_switch_log WHERE {where}", query_params)
    return {"rows": rows, "total": int(count_rows[0]["cnt"]) if count_rows else 0}
