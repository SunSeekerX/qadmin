import AsyncHTTPClient
import Foundation
import NIOCore
import NIOHTTP1
import Redis
import SQLKit
import Vapor

// 代理健康检查服务 —— 行为对齐 NestJS proxy_health.service.ts / Go ProxyHealthService。
//   - 定时/手动全量检查：抢 leader 锁（qadmin:proxy:health_check_lock，动态 TTL，CAS Lua 释放）跨后端恰好一个实例执行
//   - 单代理检查 / 批量 URL 检查 / 质量检测（出口 IP + 上游可达性评分）
//   - 健康历史写 Redis List（≤50 条，7 天 TTL，凭据脱敏）
//   - 健康状态变更回写 biz_proxy（连续失败 3 次标记不健康）+ 同步 Redis configs + 路由版本广播
//
// 通过代理发起请求：AsyncHTTPClient 的 HTTP/SOCKS5 代理配置（每次检查建临时 client，低频管理操作可接受）。
// knownGap：socks5+tls / TLS 指纹模式、运行态 recordResult（滑动窗口/熔断/动态权重）转发热路径专用，未移植。
enum ProxyHealthService {
    static let healthCheckUrl = "https://www.google.com"
    static let healthCheckTimeoutSec: Int64 = 10
    static let concurrency = 10

    struct HealthCheckResult {
        var healthy: Bool
        var latencyMs: Int
        var statusCode: Int?
        var error: String?
        var request: [String: String]?
    }

    // ========== 全量检查（leader 选举锁） ==========

    // 手动触发全量检查（带分布式锁，防重复执行；同步等待完成返回 started）
    static func tryManualCheckAll(_ req: Request) async throws -> Bool {
        try await tryLockedCheckAll(req, source: "manual")
    }

    // 定时检查（受 cronEnabled 门控，由 cron lifecycle 调用）
    static func cronCheckAll(_ app: Application) async {
        do {
            _ = try await ProxyTenant.$ignore.withValue(true) {
                try await tryLockedCheckAll(app: app, source: "cron")
            }
        } catch {
            app.logger.report(error: error)
        }
    }

    private static func tryLockedCheckAll(_ req: Request, source: String) async throws -> Bool {
        try await tryLockedCheckAll(app: req.application, source: source)
    }

    private static func tryLockedCheckAll(app: Application, source: String) async throws -> Bool {
        var proxies = try await enabledProxies(app.sql)
        if source == "cron" {
            let configs = try await app.sql.raw("SELECT tenant_id AS tenantId, config_json AS configJson FROM biz_proxy_config WHERE config_key = 'health_check'").all()
            var disabled = Set<Int>()
            for row in configs {
                let owner = try row.decode(column: "tenantId", as: Int.self)
                let raw = (try? row.decode(column: "configJson", as: String.self)) ?? "{}"
                if let data = raw.data(using: .utf8), let dict = try JSONSerialization.jsonObject(with: data) as? [String: Any], dict["cronEnabled"] as? Bool == false {
                    disabled.insert(owner)
                }
            }
            proxies = proxies.filter { !disabled.contains(Env.shared.tenantEnable ? $0.tenantId : 0) }
        }
        let batches = max(1, Int(ceil(Double(proxies.count) / Double(concurrency))))
        let estimatedMs = batches * Int(healthCheckTimeoutSec) * 1000 + 10_000
        let ttlMs = max(estimatedMs, 30_000)
        let token = "\(source):\(Int(Date().timeIntervalSince1970 * 1000))"
        let acquired = try await app.redis.set(RedisKey(ProxyPoolKeys.healthCheckLock), to: token, onCondition: .keyDoesNotExist, expiration: .milliseconds(ttlMs)).get()
        guard case .ok = acquired else { return false }
        do {
            try await checkProxies(app, proxies: proxies)
        } catch {
            app.logger.report(error: error)
        }
        _ = try? await app.redis.send(command: "EVAL", with: [RESPValue(from: ProxyLua.releaseLock), RESPValue(from: 1), RESPValue(from: ProxyPoolKeys.healthCheckLock), RESPValue(from: token)]).get()
        return true
    }

    // 并发检查（信号量限流，对齐 NestJS runConcurrent）
    private static func checkProxies(_ app: Application, proxies: [ProxyRow]) async throws {
        if proxies.isEmpty { return }
        app.logger.info("[ProxyHealth] 开始健康检查，共 \(proxies.count) 个代理")
        var healthy = 0
        await withTaskGroup(of: Bool.self) { group in
            var iterator = proxies.makeIterator()
            func submitNext() {
                guard let proxy = iterator.next() else { return }
                group.addTask {
                    await ProxyTenant.$ignore.withValue(false) {
                        await ProxyTenant.$owner.withValue(Env.shared.tenantEnable ? proxy.tenantId : 0) {
                            let result = await doCheck(proxyUrl: proxy.url, proxyName: proxy.name)
                            await onHealthChanged(app, proxyId: proxy.id, healthy: result.healthy)
                            await recordHealthCheck(app.redis, proxyId: proxy.id, result: result)
                            return result.healthy
                        }
                    }
                }
            }
            for _ in 0..<min(concurrency, proxies.count) { submitNext() }
            while let ok = await group.next() {
                if ok { healthy += 1 }
                submitNext()
            }
        }
        app.logger.info("[ProxyHealth] 健康检查完成: 健康 \(healthy), 不健康 \(proxies.count - healthy)")
    }

    // ========== 单代理 ==========

    static func checkProxyById(_ req: Request, proxyId: Int) async throws -> HealthCheckResult {
        guard let proxy = try await proxyRow(req.sql, id: proxyId) else { throw ProxyTenant.missing }
        let result = await doCheck(proxyUrl: proxy.url, proxyName: proxy.name)
        await onHealthChanged(req.application, proxyId: proxyId, healthy: result.healthy)
        await recordHealthCheck(req.redis, proxyId: proxyId, result: result)
        return result
    }

    // 批量检查 URL（不需要先创建代理）
    static func checkProxyUrls(_ req: Request, urls: [String]) async -> [[String: AnyCodable]] {
        var results = [[String: AnyCodable]](repeating: [:], count: urls.count)
        await withTaskGroup(of: (Int, HealthCheckResult).self) { group in
            var iterator = urls.enumerated().makeIterator()
            func submitNext() {
                guard let (idx, url) = iterator.next() else { return }
                group.addTask { (idx, await doCheck(proxyUrl: url, proxyName: url)) }
            }
            for _ in 0..<min(concurrency, urls.count) { submitNext() }
            while let (idx, result) = await group.next() {
                var entry: [String: AnyCodable] = ["url": AnyCodable(urls[idx]), "healthy": AnyCodable(result.healthy), "latencyMs": AnyCodable(result.latencyMs)]
                if let err = result.error { entry["error"] = AnyCodable(err) }
                results[idx] = entry
                submitNext()
            }
        }
        return results
    }

    // 执行单次健康检查（HEAD 请求，经代理隧道）
    static func doCheck(proxyUrl: String, proxyName: String) async -> HealthCheckResult {
        let start = Date()
        let requestCtx = ["url": healthCheckUrl, "method": "HEAD", "proxy": proxyUrl]
        guard let client = makeProxyClient(proxyUrl) else {
            return HealthCheckResult(healthy: false, latencyMs: 0, error: "不支持的代理协议或 URL 非法", request: requestCtx)
        }
        let result: HealthCheckResult
        do {
            var httpReq = HTTPClientRequest(url: healthCheckUrl)
            httpReq.method = .HEAD
            let res = try await client.execute(httpReq, timeout: .seconds(healthCheckTimeoutSec))
            let latencyMs = Int(Date().timeIntervalSince(start) * 1000)
            let code = Int(res.status.code)
            let healthy = code >= 200 && code < 400
            result = HealthCheckResult(healthy: healthy, latencyMs: latencyMs, statusCode: code, request: requestCtx)
        } catch {
            let latencyMs = Int(Date().timeIntervalSince(start) * 1000)
            Logger(label: "ProxyHealth").report(error: error)
            result = HealthCheckResult(healthy: false, latencyMs: latencyMs, error: String(describing: error), request: requestCtx)
        }
        try? await client.shutdown()
        return result
    }

    // 构建经代理的 HTTPClient（http/https → HTTP 代理；socks5/socks5h → SOCKS5；socks5+tls → knownGap 返回 nil）
    private static func makeProxyClient(_ proxyUrl: String) -> HTTPClient? {
        guard let comps = URLComponents(string: proxyUrl), let host = comps.host, let port = comps.port else { return nil }
        let scheme = (comps.scheme ?? "").lowercased()
        var config = HTTPClient.Configuration()
        config.timeout = HTTPClient.Configuration.Timeout(connect: .seconds(healthCheckTimeoutSec), read: .seconds(healthCheckTimeoutSec))
        config.redirectConfiguration = .disallow
        config.tlsConfiguration = {
            var tls = TLSConfiguration.makeClientConfiguration()
            tls.certificateVerification = .none
            return tls
        }()
        switch scheme {
        case "http", "https":
            if let user = comps.user, let pass = comps.password {
                config.proxy = .server(host: host, port: port, authorization: .basic(username: user, password: pass))
            } else {
                config.proxy = .server(host: host, port: port)
            }
        case "socks5", "socks5h":
            config.proxy = .socksServer(host: host, port: port)
        default:
            return nil // socks5+tls 等 knownGap
        }
        return HTTPClient(eventLoopGroupProvider: .singleton, configuration: config)
    }

    // ========== 健康状态回写 ==========

    // 健康变更：健康→清零失败计数；不健康→失败+1，连续 3 次标记 is_healthy=0。变更后同步 Redis + 广播。
    static func onHealthChanged(_ app: Application, proxyId: Int, healthy: Bool) async {
        let sql = app.sql
        let now = utcNowString()
        do {
            if healthy {
                _ = try await sql.raw("UPDATE biz_proxy SET is_healthy = 1, health_check_failures = 0, last_health_check = \(bind: now), update_time = \(bind: now) WHERE id = \(bind: proxyId)\(ProxyTenant.and())").all()
            } else {
                _ = try await sql.raw("UPDATE biz_proxy SET health_check_failures = health_check_failures + 1, last_health_check = \(bind: now), update_time = \(bind: now) WHERE id = \(bind: proxyId)\(ProxyTenant.and())").all()
                _ = try await sql.raw("UPDATE biz_proxy SET is_healthy = 0, update_time = \(bind: now) WHERE id = \(bind: proxyId) AND health_check_failures >= 3\(ProxyTenant.and())").all()
            }
            // 同步 configs Hash + 路由版本广播（其他转发实例据此重建路由表）
            try await syncProxyConfigAndBroadcast(app, proxyId: proxyId)
        } catch {
            app.logger.report(error: error)
        }
    }

    private static func syncProxyConfigAndBroadcast(_ app: Application, proxyId: Int) async throws {
        guard let p = try await ProxyPoolService.findById(app.sql, id: proxyId) else { return }
        let groupIds = try await ProxyPoolService.getProxyGroupIds(app.sql, proxyId: proxyId)
        let config = ProxyPoolService.staticConfig(from: p, groupIds: groupIds)
        let json = (try? JSONEncoder().encode(config)).flatMap { String(data: $0, encoding: .utf8) } ?? "{}"
        _ = try await app.redis.hset(String(proxyId), to: json, in: RedisKey(ProxyPoolKeys.configs)).get()
        let version = try await app.redis.increment(RedisKey(ProxyPoolKeys.routeVersion)).get()
        _ = try await app.redis.send(command: "PUBLISH", with: [RESPValue(from: ProxyPoolKeys.configChangedChannel), RESPValue(from: String(version))]).get()
    }

    // ========== 健康历史（Redis List） ==========

    static func recordHealthCheck(_ redis: RedisClient, proxyId: Int, result: HealthCheckResult) async {
        let key = ProxyPoolKeys.healthHistory(proxyId)
        var entry: [String: Any] = [
            "time": ISO8601DateFormatter().string(from: Date()),
            "healthy": result.healthy,
            "latencyMs": result.latencyMs,
        ]
        if let code = result.statusCode { entry["statusCode"] = code }
        if let err = result.error { entry["error"] = err }
        if var reqCtx = result.request { reqCtx["proxy"] = ProxyPoolCore.maskProxyUrl(reqCtx["proxy"] ?? ""); entry["request"] = reqCtx }
        let payload = (try? JSONSerialization.data(withJSONObject: entry)).flatMap { String(data: $0, encoding: .utf8) } ?? "{}"
        do {
            _ = try await redis.send(command: "LPUSH", with: [RESPValue(from: key), RESPValue(from: payload)]).get()
            _ = try await redis.send(command: "LTRIM", with: [RESPValue(from: key), RESPValue(from: 0), RESPValue(from: ProxyPoolKeyLimits.healthHistoryMax - 1)]).get()
            _ = try await redis.send(command: "EXPIRE", with: [RESPValue(from: key), RESPValue(from: ProxyPoolKeyTTL.healthHistorySec)]).get()
        } catch {
            Logger(label: "ProxyHealth").report(error: error)
        }
    }

    static func getHealthHistory(_ redis: RedisClient, proxyId: Int) async throws -> [AnyCodable] {
        let key = ProxyPoolKeys.healthHistory(proxyId)
        let resp = try await redis.send(command: "LRANGE", with: [RESPValue(from: key), RESPValue(from: 0), RESPValue(from: -1)]).get()
        guard let arr = resp.array else { return [] }
        return arr.compactMap { item -> AnyCodable? in
            guard let raw = item.string, let data = raw.data(using: .utf8) else { return nil }
            return try? JSONDecoder().decode(AnyCodable.self, from: data)
        }
    }

    static func clearHealthHistory(_ redis: RedisClient, proxyId: Int) async throws {
        _ = try await redis.delete([RedisKey(ProxyPoolKeys.healthHistory(proxyId))]).get()
    }

    // ========== 质量检测 ==========

    static func checkProxyQuality(_ req: Request, proxyId: Int) async throws -> AnyCodable {
        guard let proxy = try await proxyRow(req.sql, id: proxyId) else { throw ProxyTenant.missing }
        guard let client = makeProxyClient(proxy.url) else { throw apiError("不支持的代理协议或 URL 非法") }
        let result = await runQualityCheck(client, proxyId: proxyId)
        try? await client.shutdown()
        return result
    }

    private static func runQualityCheck(_ client: HTTPClient, proxyId: Int) async -> AnyCodable {
        var items: [[String: Any]] = []
        var exitIp = ""
        var exitRegion = ""
        var baseLatencyMs = 0

        // 1. 基础连通性（取出口 IP）
        let baseStart = Date()
        do {
            var ipReq = HTTPClientRequest(url: "http://ip-api.com/json/?fields=query,country,regionName")
            ipReq.method = .GET
            let res = try await client.execute(ipReq, timeout: .seconds(8))
            let latency = Int(Date().timeIntervalSince(baseStart) * 1000)
            let code = Int(res.status.code)
            let body = try await res.body.collect(upTo: 1 << 20)
            let data = Data(buffer: body)
            if code == 200, let obj = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any], let query = obj["query"] as? String {
                exitIp = query
                exitRegion = [obj["country"] as? String, obj["regionName"] as? String].compactMap { $0 }.joined(separator: " / ")
                baseLatencyMs = latency
                items.append(["target": "base_connectivity", "status": "pass", "httpStatus": 200, "latencyMs": latency, "message": "出口 IP: \(query)"])
            } else {
                items.append(["target": "base_connectivity", "status": "fail", "httpStatus": code, "latencyMs": latency, "message": "意外状态码 \(code)"])
            }
        } catch {
            Logger(label: "ProxyHealth").report(error: error)
            items.append(["target": "base_connectivity", "status": "fail", "latencyMs": Int(Date().timeIntervalSince(baseStart) * 1000), "message": "无法获取出口 IP"])
        }

        // 2-5. 上游可达性（串行；管理后台低频，AsyncHTTPClient 并发对同一 client 亦可，保守串行）
        let upstreams: [(target: String, url: String, method: HTTPMethod, body: String?, allowed: [Int])] = [
            ("openai", "https://api.openai.com/v1/models", .GET, nil, [200, 401]),
            ("anthropic", "https://api.anthropic.com/v1/messages", .GET, nil, [401, 405, 400]),
            ("gemini", "https://generativelanguage.googleapis.com/$discovery/rest", .GET, nil, [200]),
            ("codex", "https://codex.openai.com/v1/responses", .POST, "{}", [401]),
        ]
        for us in upstreams {
            let start = Date()
            do {
                var r = HTTPClientRequest(url: us.url)
                r.method = us.method
                if let b = us.body { r.headers.add(name: "content-type", value: "application/json"); r.body = .bytes(ByteBuffer(string: b)) }
                let res = try await client.execute(r, timeout: .seconds(10))
                items.append(judgeUpstream(target: us.target, httpStatus: Int(res.status.code), latencyMs: Int(Date().timeIntervalSince(start) * 1000), allowed: us.allowed))
            } catch {
                Logger(label: "ProxyHealth").report(error: error)
                items.append(["target": us.target, "status": "fail", "latencyMs": Int(Date().timeIntervalSince(start) * 1000), "message": String(describing: error).prefix(200).description])
            }
        }

        // 评分
        var score = 100
        for item in items {
            if (item["status"] as? String) == "warn" { score -= 10 }
            if (item["status"] as? String) == "fail" { score -= 22 }
        }
        score = max(0, score)
        var grade = "F"
        if score >= 90 { grade = "A" } else if score >= 75 { grade = "B" } else if score >= 60 { grade = "C" } else if score >= 40 { grade = "D" }
        let passCount = items.filter { ($0["status"] as? String) == "pass" }.count
        let warnCount = items.filter { ($0["status"] as? String) == "warn" }.count
        let failCount = items.filter { ($0["status"] as? String) == "fail" }.count

        return AnyCodable([
            "proxyId": proxyId, "score": score, "grade": grade,
            "summary": "通过 \(passCount) 项，告警 \(warnCount) 项，失败 \(failCount) 项",
            "exitIp": exitIp, "exitRegion": exitRegion, "baseLatencyMs": baseLatencyMs,
            "checkedAt": Int(Date().timeIntervalSince1970 * 1000), "items": items,
        ])
    }

    private static func judgeUpstream(target: String, httpStatus: Int, latencyMs: Int, allowed: [Int]) -> [String: Any] {
        if httpStatus == 403 { return ["target": target, "status": "fail", "httpStatus": httpStatus, "latencyMs": latencyMs, "message": "IP 被封禁"] }
        if httpStatus == 429 { return ["target": target, "status": "warn", "httpStatus": httpStatus, "latencyMs": latencyMs, "message": "被限流 (429)"] }
        if allowed.contains(httpStatus) {
            let pass = httpStatus >= 200 && httpStatus < 300
            return ["target": target, "status": pass ? "pass" : "warn", "httpStatus": httpStatus, "latencyMs": latencyMs, "message": pass ? "正常" : "可达 (\(httpStatus))"]
        }
        return ["target": target, "status": "fail", "httpStatus": httpStatus, "latencyMs": latencyMs, "message": "非预期状态码 \(httpStatus)"]
    }

    // ========== 内部行查询 ==========

    struct ProxyRow: Content {
        var id: Int; var tenantId: Int; var name: String; var url: String; var status: Int; var isHealthy: Int
        var baseWeight: Int; var tier: Int; var softConcurrencyLimit: Int; var hardConcurrencyLimit: Int; var fallbackMode: String
    }

    private static let proxyRowCols: SQLQueryString = """
        SELECT id, tenant_id AS tenantId, name, url, status, is_healthy AS isHealthy, base_weight AS baseWeight, tier,
               soft_concurrency_limit AS softConcurrencyLimit, hard_concurrency_limit AS hardConcurrencyLimit, fallback_mode AS fallbackMode
        FROM biz_proxy
        """

    private static func enabledProxies(_ sql: SQLDatabase) async throws -> [ProxyRow] {
        var q: SQLQueryString = proxyRowCols
        q += " WHERE status = \(bind: ProxyStatus.enabled)\(ProxyTenant.and())"
        return try await sql.raw(q).all(decoding: ProxyRow.self)
    }

    private static func proxyRow(_ sql: SQLDatabase, id: Int) async throws -> ProxyRow? {
        var q: SQLQueryString = proxyRowCols
        q += " WHERE id = \(bind: id)\(ProxyTenant.and()) LIMIT 1"
        return try await sql.raw(q).first(decoding: ProxyRow.self)
    }
}
