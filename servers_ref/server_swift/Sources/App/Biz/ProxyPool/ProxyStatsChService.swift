import Foundation
import Vapor

// 代理 ClickHouse 统计服务 —— 对齐 NestJS proxy_stats_ch.service.ts 查询子集。
// 弱依赖：CH 未配置/不可用 → 抛 503（BizError code:503），controller 由 EnvelopeErrorMiddleware 渲染，不阻塞其他模块。
// 查询表 biz_proxy_request_log / biz_proxy_switch_log（90/30 天 TTL，见 clickhouse_ddl.sql）。
// 注入防护：timeRange/bucket 白名单；proxyId 为 Int 直拼；字符串过滤(contextKey/switchSource)单引号转义。
// knownGap：写入（insertRequestLogs/insertSwitchLogs）转发热路径专用——swift 不承载转发流量，未移植，仅查询。
final class ProxyStatsChService: @unchecked Sendable {
    static let shared = ProxyStatsChService()
    private init() {}

    private var configured: Bool { Env.shared.clickhouseUrl != nil }

    // ========== HTTP 查询（FORMAT JSON）==========

    private func query(_ client: Client, _ sql: String) async throws -> [[String: AnyCodable]] {
        guard let baseUrl = Env.shared.clickhouseUrl else { throw degraded() }
        var scopedSql = sql
        if Env.shared.tenantEnable, !ProxyTenant.ignore {
            let tenantId = try ProxyTenant.requiredId()
            if let range = sql.range(of: " WHERE ") {
                scopedSql.replaceSubrange(range, with: " WHERE tenant_id = \(tenantId) AND ")
            }
        }
        let db = Env.shared.clickhouseDatabase
        let uri = URI(string: "\(baseUrl)/?database=\(db)&default_format=JSON")
        let res = try await client.post(uri) { out in
            out.headers.add(name: "X-ClickHouse-User", value: Env.shared.clickhouseUser)
            out.headers.add(name: "X-ClickHouse-Key", value: Env.shared.clickhousePassword)
            out.body = ByteBuffer(string: scopedSql)
        }
        guard res.status.code >= 200 && res.status.code < 300, let body = res.body else { throw degraded() }
        let decoded = try JSONDecoder().decode(ChStatsResponse.self, from: Data(buffer: body))
        return decoded.data
    }

    private func degraded() -> BizError { BizError(bizCode: "", code: 503, messageText: "ClickHouse 统计服务不可用", args: [:]) }

    private func esc(_ s: String) -> String { s.replacingOccurrences(of: "'", with: "\\'") }

    // 时间范围白名单（对齐 NestJS resolveTimeRange）
    private func resolveTimeRange(_ tr: String) -> String {
        ["1h": "1 HOUR", "6h": "6 HOUR", "24h": "24 HOUR", "7d": "7 DAY", "30d": "30 DAY"][tr] ?? "1 HOUR"
    }

    // 时间桶白名单（对齐 NestJS resolveTimeBucket）
    private func resolveTimeBucket(_ tr: String) -> String {
        if tr == "7d" || tr == "30d" { return "toStartOfHour(event_time)" }
        if tr == "24h" { return "toStartOfFiveMinutes(event_time)" }
        return "toStartOfMinute(event_time)"
    }

    // ========== 仪表盘 ==========

    func queryDashboard(_ client: Client, timeRange: String) async throws -> AnyCodable {
        guard configured else { throw degraded() }
        let interval = resolveTimeRange(timeRange)
        async let errorStats = queryErrorStats(client, interval)
        async let latencyTrend = queryLatencyTrendGlobal(client, interval, timeRange)
        async let trafficDist = queryTrafficDist(client, interval)
        async let summary = querySummary(client, interval)
        return AnyCodable([
            "errorStats": try await errorStats,
            "latencyTrend": try await latencyTrend,
            "trafficDist": try await trafficDist,
            "summary": try await summary,
        ])
    }

    private func queryErrorStats(_ client: Client, _ interval: String) async throws -> [String: Any] {
        let byProxy = try await query(client, "SELECT proxy_id, error_type, count() AS cnt FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL \(interval) AND success = 0 GROUP BY proxy_id, error_type ORDER BY proxy_id")
        let byContext = try await query(client, "SELECT context_key, error_type, count() AS cnt FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL \(interval) AND success = 0 GROUP BY context_key, error_type ORDER BY context_key")
        return ["byProxy": unwrap(byProxy), "byContext": unwrap(byContext)]
    }

    private func queryLatencyTrendGlobal(_ client: Client, _ interval: String, _ timeRange: String) async throws -> [[String: Any]] {
        let bucket = resolveTimeBucket(timeRange)
        let rows = try await query(client, "SELECT \(bucket) AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL \(interval) GROUP BY minute ORDER BY minute")
        return unwrap(rows)
    }

    private func queryTrafficDist(_ client: Client, _ interval: String) async throws -> [[String: Any]] {
        let rows = try await query(client, "SELECT proxy_id, count() AS requests FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL \(interval) GROUP BY proxy_id ORDER BY requests DESC")
        return unwrap(rows)
    }

    private func querySummary(_ client: Client, _ interval: String) async throws -> [String: Any] {
        let rows = try await query(client, "SELECT count() AS total, countIf(success = 1) AS success, avg(latency_ms) AS avg_latency FROM biz_proxy_request_log WHERE event_time >= now() - INTERVAL \(interval)")
        return rows.first.map { $0.mapValues { $0.value } } ?? ["total": "0", "success": "0", "avg_latency": "0"]
    }

    // ========== 单代理延迟趋势 ==========

    func queryLatencyTrend(_ client: Client, proxyId: Int, timeRange: String, contextKey: String?) async throws -> AnyCodable {
        guard configured else { throw degraded() }
        let interval = resolveTimeRange(timeRange)
        let bucket = resolveTimeBucket(timeRange)
        let ctxFilter = (contextKey?.isEmpty == false) ? "AND context_key = '\(esc(contextKey!))'" : ""
        let rows = try await query(client, "SELECT \(bucket) AS minute, avg(latency_ms) AS avg_latency, quantile(0.95)(latency_ms) AS p95, quantile(0.99)(latency_ms) AS p99, count() AS requests, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE proxy_id = \(proxyId) AND event_time >= now() - INTERVAL \(interval) \(ctxFilter) GROUP BY minute ORDER BY minute")
        return AnyCodable(unwrap(rows))
    }

    // ========== 单代理历史 Context 统计 ==========

    func queryContextHistory(_ client: Client, proxyId: Int, timeRange: String) async throws -> AnyCodable {
        guard configured else { throw degraded() }
        let interval = resolveTimeRange(timeRange)
        let rows = try await query(client, "SELECT context_key, count() AS requests, countIf(success = 1) / count() AS success_rate, avg(latency_ms) AS avg_latency, countIf(success = 0) AS errors FROM biz_proxy_request_log WHERE proxy_id = \(proxyId) AND event_time >= now() - INTERVAL \(interval) GROUP BY context_key")
        return AnyCodable(unwrap(rows))
    }

    // ========== 切换日志 ==========

    func querySwitchLogs(_ client: Client, proxyId: Int?, switchSource: String?, contextKey: String?, limit: Int, offset: Int) async throws -> AnyCodable {
        guard configured else { throw degraded() }
        var conditions = ["1 = 1"]
        if let pid = proxyId, pid > 0 { conditions.append("(proxy_id_from = \(pid) OR proxy_id_to = \(pid))") }
        if let src = switchSource, !src.isEmpty { conditions.append("switch_source = '\(esc(src))'") }
        if let ctx = contextKey, !ctx.isEmpty { conditions.append("context_key = '\(esc(ctx))'") }
        let safeLimit = min(max(limit, 1), 1000)
        let safeOffset = max(offset, 0)
        let whereClause = conditions.joined(separator: " AND ")
        let rows = try await query(client, "SELECT event_time, proxy_id_from, proxy_id_to, context_key, switch_source, channel_id, channel_key_id, reason, detail FROM biz_proxy_switch_log WHERE \(whereClause) ORDER BY event_time DESC LIMIT \(safeLimit) OFFSET \(safeOffset)")
        let countRows = try await query(client, "SELECT count() AS cnt FROM biz_proxy_switch_log WHERE \(whereClause)")
        let total = chInt(countRows.first?["cnt"])
        return AnyCodable(["rows": unwrap(rows), "total": total])
    }

    private func unwrap(_ rows: [[String: AnyCodable]]) -> [[String: Any]] {
        rows.map { $0.mapValues { $0.value } }
    }
}

// CH HTTP FORMAT JSON 响应
private struct ChStatsResponse: Decodable {
    var data: [[String: AnyCodable]]
}
