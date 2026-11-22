import AsyncHTTPClient
import Foundation
import NIOCore
import NIOHTTP1
import Redis
import SQLKit
import Vapor

// 代理压测服务 —— 对齐 NestJS proxy_stress.service.ts 的任务状态机 + SSE 契约。
// 跨 worker 运行态契约（逐字对齐，共库部署关键）：
//   - 任务元数据 Hash qadmin:proxy:stress:task:{taskId}（任何 worker 可读，TTL 10min）
//   - 进度快照经 Pub/Sub qadmin:proxy:stress:progress:{taskId} 广播，SSE 连接所在 worker 订阅转发
//   - 停止信号经 Pub/Sub qadmin:proxy:stress:stop:{taskId}，运行该任务的 worker 订阅后取消
//   - 全局并发 qadmin:proxy:stress:active_count（INCR/DECR），上限 MAX_CONCURRENT_TASKS
// 负载生成经 AsyncHTTPClient 走代理隧道（HTTP/SOCKS5）。
// knownGap：socks5+tls 隧道、socks_diag 的 raw-socket 握手拆分/DNS 泄漏/长连接/复用测量（转发热路径专用，未移植）——
//           socks_diag 模式仅做 HTTP 层 IP 轮转检测，其余子项返回 null + 说明。
enum ProxyStressService {

    // ========== 预设目标（逐字对齐 NestJS PRESET_TARGETS） ==========

    static let presetTargets: [[String: String]] = [
        ["id": "google", "label": "Google", "url": "https://www.google.com", "method": "HEAD"],
        ["id": "cloudflare", "label": "Cloudflare", "url": "https://1.1.1.1/cdn-cgi/trace", "method": "GET"],
        ["id": "openai", "label": "OpenAI API", "url": "https://api.openai.com/v1/models", "method": "GET"],
        ["id": "anthropic", "label": "Anthropic API", "url": "https://api.anthropic.com/v1/messages", "method": "GET"],
        ["id": "gemini", "label": "Gemini API", "url": "https://generativelanguage.googleapis.com/$discovery/rest", "method": "GET"],
        ["id": "httpbin", "label": "HTTPBin", "url": "https://httpbin.org/get", "method": "GET"],
    ]

    static func getPresetTargets() -> [AnyCodable] { presetTargets.map { AnyCodable($0) } }

    // ========== 输入校验和上限（对齐 NestJS validateAndClamp） ==========

    private static let validModes: Set<String> = ["count", "duration", "step", "bandwidth", "explore", "socks_diag"]
    private static let validMethods: Set<String> = ["HEAD", "GET", "POST", "PUT", "DELETE", "OPTIONS"]

    // 钳制后的规范化请求
    struct NormalizedRequest {
        var proxyId: Int
        var targetUrl: String
        var method: String
        var mode: String
        var concurrency: Int
        var totalCount: Int
        var durationSec: Int
        var timeoutSec: Int
        var steps: [Int]
        var stepSeconds: Int
        var bandwidthUrl: String
        var bandwidthSamples: Int
        var errorThreshold: Double
        var latencyThreshold: Int
        var socksSamples: Int
        var keepAliveSec: Int
    }

    private static func clamp(_ val: Int?, _ minV: Int, _ def: Int, _ maxV: Int) -> Int {
        min(max(val ?? def, minV), maxV)
    }

    private static func validateAndClamp(_ dto: ReqStressTest) throws -> NormalizedRequest {
        let mode = dto.mode ?? ""
        if !validModes.contains(mode) { throw apiError("无效的压测模式: \(mode.isEmpty ? "(空)" : mode)，可选: \(validModes.sorted().joined(separator: ", "))") }
        let method = (dto.method ?? "").uppercased()
        var n = NormalizedRequest(
            proxyId: dto.proxyId,
            targetUrl: (dto.targetUrl?.isEmpty == false) ? dto.targetUrl! : "https://www.google.com",
            method: validMethods.contains(method) ? method : "HEAD",
            mode: mode,
            concurrency: clamp(dto.concurrency, 1, 10, 500),
            totalCount: clamp(dto.totalCount, 1, 100, 100_000),
            durationSec: clamp(dto.durationSec, 1, 10, 300),
            timeoutSec: clamp(dto.timeoutSec, 1, 15, 60),
            steps: [], stepSeconds: 10,
            bandwidthUrl: "https://speed.cloudflare.com/__down?bytes=10000000", bandwidthSamples: 3,
            errorThreshold: 15, latencyThreshold: 5000,
            socksSamples: 5, keepAliveSec: 30
        )
        if mode == "step" {
            var steps = (dto.steps?.isEmpty == false) ? dto.steps! : [10, 50, 100, 200]
            if steps.count > 10 { steps = Array(steps.prefix(10)) }
            n.steps = steps.map { clamp($0, 1, 10, 1000) }
            n.stepSeconds = clamp(dto.stepSeconds, 5, 10, 60)
        }
        if mode == "bandwidth" {
            n.bandwidthUrl = (dto.bandwidthUrl?.isEmpty == false) ? dto.bandwidthUrl! : "https://speed.cloudflare.com/__down?bytes=10000000"
            n.bandwidthSamples = clamp(dto.bandwidthSamples, 1, 3, 20)
        }
        if mode == "explore" {
            n.errorThreshold = Double(clamp(dto.errorThreshold.map { Int($0) }, 1, 15, 100))
            n.latencyThreshold = clamp(dto.latencyThreshold, 100, 5000, 30000)
            n.stepSeconds = clamp(dto.stepSeconds, 5, 10, 60)
        }
        if mode == "socks_diag" {
            n.socksSamples = clamp(dto.socksSamples, 1, 5, 20)
            n.keepAliveSec = clamp(dto.keepAliveSec, 5, 30, 120)
        }
        return n
    }

    // ========== 任务管理（Redis 全局状态） ==========

    // 启动压测任务，返回 { taskId, ticket }
    static func startTask(_ app: Application, _ dto: ReqStressTest) async throws -> (taskId: String, ticket: String) {
        if dto.proxyId <= 0 { throw apiError("proxyId 必填") }
        let req = try validateAndClamp(dto)
        let owner = try ProxyTenant.requiredId()
        guard let proxy = try await proxyRow(app.sql, id: req.proxyId) else { throw ProxyTenant.missing }

        // Redis 原子检查并发限制
        let activeCount = try await app.redis.increment(RedisKey(ProxyStressKeys.activeCount)).get()
        if activeCount > ProxyStressKeyLimits.maxConcurrentTasks {
            _ = try? await app.redis.decrement(RedisKey(ProxyStressKeys.activeCount)).get()
            throw apiError("最多同时运行 \(ProxyStressKeyLimits.maxConcurrentTasks) 个压测任务")
        }
        _ = try? await app.redis.expire(RedisKey(ProxyStressKeys.activeCount), after: .seconds(Int64(ProxyStressKeyTTL.activeCountSec))).get()

        let taskId = randomHex(16)
        let ticket = randomHex(16)
        let taskKey = RedisKey(ProxyStressKeys.task(taskId))
        let index = RedisKey(ProxyStressKeys.tenantTasks(owner))
        do {
            _ = try await app.redis.hmset([
                "status": "running", "ticket": ticket, "createdAt": String(Int(Date().timeIntervalSince1970 * 1000)),
                "proxyId": String(req.proxyId), "mode": req.mode, "tenantId": String(owner),
            ], in: taskKey).get()
            _ = try await app.redis.expire(taskKey, after: .seconds(Int64(ProxyStressKeyTTL.taskSec))).get()
            _ = try await app.redis.sadd([taskId], to: index).get()
            _ = try await app.redis.expire(index, after: .seconds(Int64(ProxyStressKeyTTL.taskSec))).get()
        } catch {
            _ = try? await app.redis.srem([taskId], from: index).get()
            _ = try? await app.redis.delete([taskKey]).get()
            _ = try? await app.redis.decrement(RedisKey(ProxyStressKeys.activeCount)).get()
            throw error
        }

        // 后台执行（detached：脱离请求生命周期）；注册到本地 registry 供跨 worker 停止信号取消
        let runTask = Task.detached {
            await runAndFinalize(app, taskId: taskId, req: req, proxy: proxy, owner: owner)
        }
        await StressTaskRegistry.shared.register(taskId, task: runTask)

        // 订阅本任务的跨 worker 停止信号（仅运行该任务的 worker 订阅，收到则取消本地 Task）
        let stopChannel = RedisChannelName(ProxyStressKeys.stopChannel(taskId))
        app.redis.subscribe(to: stopChannel, messageReceiver: { _, _ in
            Task { _ = await StressTaskRegistry.shared.cancel(taskId) }
        }).whenFailure { app.logger.report(error: $0) }

        return (taskId, ticket)
    }

    // 执行 + 落终态（done/stopped/error），发布终态快照，DECR active_count
    private static func runAndFinalize(_ app: Application, taskId: String, req: NormalizedRequest, proxy: StressProxyRow, owner: Int) async {
        let taskKey = RedisKey(ProxyStressKeys.task(taskId))
        let index = RedisKey(ProxyStressKeys.tenantTasks(owner))

        // 运行期间定时续租 TTL（对齐 NestJS RENEW_INTERVAL_MS=60s）
        let renewTask = Task.detached {
            while !Task.isCancelled {
                try? await Task.sleep(nanoseconds: 60_000_000_000)
                if Task.isCancelled { break }
                _ = try? await app.redis.expire(taskKey, after: .seconds(Int64(ProxyStressKeyTTL.taskSec))).get()
                _ = try? await app.redis.expire(index, after: .seconds(Int64(ProxyStressKeyTTL.taskSec))).get()
                _ = try? await app.redis.expire(RedisKey(ProxyStressKeys.activeCount), after: .seconds(Int64(ProxyStressKeyTTL.activeCountSec))).get()
            }
        }

        let onProgress: @Sendable ([String: Any]) -> Void = { snap in
            publish(app, ProxyStressKeys.progressChannel(taskId), snap)
        }

        do {
            let result = try await runStressTest(app, proxy: proxy, req: req, onProgress: onProgress)
            let stopped = Task.isCancelled
            let status = stopped ? "stopped" : "done"
            let resultJson = jsonString(result)
            _ = try? await app.redis.hmset(["status": status, "result": resultJson], in: taskKey).get()
            _ = try? await app.redis.expire(taskKey, after: .seconds(Int64(ProxyStressKeyTTL.taskSec))).get()
            publish(app, ProxyStressKeys.progressChannel(taskId), ["type": status, "data": result])
        } catch {
            app.logger.report(error: error)
            let msg = String(describing: error)
            _ = try? await app.redis.hmset(["status": "error", "error": msg], in: taskKey).get()
            _ = try? await app.redis.expire(taskKey, after: .seconds(Int64(ProxyStressKeyTTL.taskSec))).get()
            publish(app, ProxyStressKeys.progressChannel(taskId), ["type": "error", "data": ["error": msg]])
        }

        renewTask.cancel()
        _ = try? await app.redis.srem([taskId], from: index).get()
        await StressTaskRegistry.shared.unregister(taskId)
        _ = try? await app.redis.unsubscribe(from: RedisChannelName(ProxyStressKeys.stopChannel(taskId))).get()
        _ = try? await app.redis.decrement(RedisKey(ProxyStressKeys.activeCount)).get()
    }

    // 停止任务：本 worker 直接取消；否则发 Pub/Sub 停止信号给运行该任务的 worker
    static func stopTask(_ app: Application, taskId: String) async throws {
        let data = try await app.redis.hgetall(from: RedisKey(ProxyStressKeys.task(taskId))).get()
        guard Int(data["tenantId"]?.string ?? "0") == (try ProxyTenant.requiredId()), !data.isEmpty else { throw ProxyTenant.missing }
        if await StressTaskRegistry.shared.cancel(taskId) { return }
        guard data["status"]?.string == "running" else { return }
        _ = try await app.redis.send(command: "PUBLISH", with: [RESPValue(from: ProxyStressKeys.stopChannel(taskId)), RESPValue(from: "stop")]).get()
    }

    // 只读取所属租户索引；分批发出请求，再逐项检查命令结果和 owner。
    static func listTasks(_ redis: RedisClient) async throws -> [AnyCodable] {
        let owner = try ProxyTenant.requiredId()
        let index = RedisKey(ProxyStressKeys.tenantTasks(owner))
        let members = try await redis.send(command: "SMEMBERS", with: [RESPValue(from: ProxyStressKeys.tenantTasks(owner))]).get()
        let ids = (members.array ?? []).compactMap { $0.string }
        var tasks: [[String: Any]] = []
        for offset in stride(from: 0, to: ids.count, by: 500) {
            let batch = Array(ids[offset..<min(offset + 500, ids.count)])
            let reads = batch.map { redis.hgetall(from: RedisKey(ProxyStressKeys.task($0))) }
            for (taskId, read) in zip(batch, reads) {
                let data = try await read.get()
                guard data["status"]?.string == "running", Int(data["tenantId"]?.string ?? "0") == owner else {
                    _ = try await redis.srem([taskId], from: index).get()
                    continue
                }
                tasks.append([
                    "taskId": taskId,
                    "status": data["status"]?.string ?? "",
                    "createdAt": Int(data["createdAt"]?.string ?? "") ?? 0,
                    "proxyId": Int(data["proxyId"]?.string ?? "") ?? 0,
                    "mode": data["mode"]?.string ?? "",
                ])
            }
        }
        tasks.sort { ($0["createdAt"] as? Int ?? 0) > ($1["createdAt"] as? Int ?? 0) }
        return tasks.map { AnyCodable($0) }
    }

    // ========== SSE 流式（任何 worker 可 serve；ticket 鉴权） ==========

    static func streamSSE(_ req: Request, taskId: String, ticket: String?) async throws -> Response {
        let app = req.application
        let taskKey = RedisKey(ProxyStressKeys.task(taskId))
        let taskData = try await app.redis.hgetall(from: taskKey).get()
        guard let status = taskData["status"]?.string else { throw Abort(.notFound, reason: "任务不存在") }
        guard let ticket, ticket == taskData["ticket"]?.string else { throw Abort(.forbidden, reason: "ticket 无效") }

        let response = Response(status: .ok)
        response.headers.replaceOrAdd(name: .contentType, value: "text/event-stream")
        response.headers.replaceOrAdd(name: .cacheControl, value: "no-cache")
        response.headers.replaceOrAdd(name: .connection, value: "keep-alive")
        response.headers.replaceOrAdd(name: "X-Accel-Buffering", value: "no")

        let terminal: Set<String> = ["done", "error", "stopped"]
        let initialResult = taskData["result"]?.string
        let initialError = taskData["error"]?.string

        response.body = .init(asyncStream: { writer in
            func writeSSE(_ raw: String) async throws {
                try await writer.write(.buffer(ByteBuffer(string: "data: \(raw)\n\n")))
            }

            try await writeSSE(jsonString(["type": "connected", "data": ["taskId": taskId, "status": status]]))

            // 初次读取已是终态：直接补发结果/错误
            if terminal.contains(status) {
                if let r = initialResult { try await writeSSE("{\"type\":\"\(status)\",\"data\":\(r)}") }
                else if let e = initialError { try await writeSSE(jsonString(["type": status, "data": ["error": e]])) }
                try await writer.write(.end)
                return
            }

            // 先订阅 Pub/Sub，再回读终态，消除竞态窗口
            let channel = RedisChannelName(ProxyStressKeys.progressChannel(taskId))
            let (stream, continuation) = AsyncStream<String>.makeStream()
            do {
                try await app.redis.subscribe(to: channel, messageReceiver: { _, message in
                    if let s = message.string { continuation.yield(s) }
                }).get()
            } catch {
                app.logger.report(error: error)
                try await writer.write(.end)
                return
            }

            // 订阅建立后回读一次终态，补发窗口期内已完成的任务
            let recheck = try? await app.redis.hgetall(from: taskKey).get()
            if let rstatus = recheck?["status"]?.string, terminal.contains(rstatus) {
                if let r = recheck?["result"]?.string { try? await writeSSE("{\"type\":\"\(rstatus)\",\"data\":\(r)}") }
                else if let e = recheck?["error"]?.string { try? await writeSSE(jsonString(["type": rstatus, "data": ["error": e]])) }
                continuation.finish()
                _ = try? await app.redis.unsubscribe(from: channel).get()
                try await writer.write(.end)
                return
            }

            // 转发进度（客户端断开 → write 抛错 → 结束并取消订阅）
            do {
                for await raw in stream {
                    try await writeSSE(raw)
                    if let data = raw.data(using: .utf8),
                       let obj = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
                       let type = obj["type"] as? String, terminal.contains(type) { break }
                }
                try await writer.write(.end)
            } catch {
                // 客户端断开等：静默结束
            }
            continuation.finish()
            _ = try? await app.redis.unsubscribe(from: channel).get()
        })
        return response
    }

    // ========== Pub/Sub 发布工具 ==========

    private static func publish(_ app: Application, _ channel: String, _ payload: [String: Any]) {
        let raw = jsonString(payload)
        app.redis.send(command: "PUBLISH", with: [RESPValue(from: channel), RESPValue(from: raw)])
            .whenFailure { app.logger.report(error: $0) }
    }

    // ========== 核心压测逻辑 ==========

    private static func runStressTest(_ app: Application, proxy: StressProxyRow, req: NormalizedRequest, onProgress: @escaping @Sendable ([String: Any]) -> Void) async throws -> [String: Any] {
        app.logger.info("[ProxyStress] 开始压测: 代理=\(proxy.name) mode=\(req.mode) concurrency=\(req.concurrency) target=\(req.targetUrl)")

        var result: [String: Any]
        switch req.mode {
        case "step": result = try await runStepMode(proxy, req, onProgress)
        case "duration": result = try await runDurationMode(proxy, req, onProgress)
        case "bandwidth": result = try await runBandwidthMode(proxy, req, onProgress)
        case "explore": result = try await runExploreMode(proxy, req, onProgress)
        case "socks_diag": result = try await runSocksDiagMode(proxy, req, onProgress)
        default: result = try await runCountMode(proxy, req, onProgress)
        }

        result["proxyId"] = proxy.id
        result["proxyName"] = proxy.name
        result["proxyUrl"] = ProxyPoolCore.maskProxyUrl(proxy.url)
        result["targetUrl"] = req.targetUrl
        result["mode"] = req.mode
        app.logger.info("[ProxyStress] 压测完成: 代理=\(proxy.name) total=\(result["totalRequests"] ?? 0) success=\(result["successCount"] ?? 0) fail=\(result["failCount"] ?? 0)")
        return result
    }

    // ---------- 定量 ----------
    private static func runCountMode(_ proxy: StressProxyRow, _ req: NormalizedRequest, _ onProgress: @escaping @Sendable ([String: Any]) -> Void) async throws -> [String: Any] {
        guard let client = makeProxyClient(proxy.url, timeoutSec: Int64(req.timeoutSec)) else { throw apiError("不支持的代理协议或 URL 非法（socks5+tls 未移植）") }
        defer { client.shutdown { _ in } }
        let collector = LatencyCollector()
        let startMs = nowMs()
        let progress = startProgressTimer(req.totalCount, req.concurrency, startMs, collector, onProgress)
        await runConcurrent(req.totalCount, req.concurrency) { await doRequest(req.method, req.targetUrl, client, req.timeoutSec, collector) }
        progress.cancel()
        return await collector.buildResult(nowMs() - startMs, req.concurrency)
    }

    // ---------- 定时 ----------
    private static func runDurationMode(_ proxy: StressProxyRow, _ req: NormalizedRequest, _ onProgress: @escaping @Sendable ([String: Any]) -> Void) async throws -> [String: Any] {
        guard let client = makeProxyClient(proxy.url, timeoutSec: Int64(req.timeoutSec)) else { throw apiError("不支持的代理协议或 URL 非法（socks5+tls 未移植）") }
        defer { client.shutdown { _ in } }
        let collector = LatencyCollector()
        let startMs = nowMs()
        let progress = startProgressTimer(0, req.concurrency, startMs, collector, onProgress)
        await runForDuration(req.durationSec * 1000, req.concurrency) { await doRequest(req.method, req.targetUrl, client, req.timeoutSec, collector) }
        progress.cancel()
        return await collector.buildResult(nowMs() - startMs, req.concurrency)
    }

    // ---------- 阶梯 ----------
    private static func runStepMode(_ proxy: StressProxyRow, _ req: NormalizedRequest, _ onProgress: @escaping @Sendable ([String: Any]) -> Void) async throws -> [String: Any] {
        guard let client = makeProxyClient(proxy.url, timeoutSec: Int64(req.timeoutSec)) else { throw apiError("不支持的代理协议或 URL 非法（socks5+tls 未移植）") }
        defer { client.shutdown { _ in } }
        let allCollector = LatencyCollector()
        let totalStartMs = nowMs()
        var stepResults: [[String: Any]] = []
        for concurrency in req.steps {
            if concurrency < 1 || Task.isCancelled { continue }
            let stepCollector = LatencyCollector()
            let stepStartMs = nowMs()
            let progress = startProgressTimer(0, concurrency, stepStartMs, stepCollector, onProgress)
            await runForDuration(req.stepSeconds * 1000, concurrency) { await doRequest(req.method, req.targetUrl, client, req.timeoutSec, stepCollector) }
            progress.cancel()
            let stepRes = await stepCollector.buildStepResult(nowMs() - stepStartMs, concurrency)
            stepResults.append(stepRes)
            await allCollector.merge(stepCollector)
            onProgress(["type": "step_complete", "data": stepRes])
        }
        let finalConcurrency = (stepResults.last?["concurrency"] as? Int) ?? 0
        var result = await allCollector.buildResult(nowMs() - totalStartMs, finalConcurrency)
        result["steps"] = stepResults
        return result
    }

    // ---------- 探索 ----------
    private static func runExploreMode(_ proxy: StressProxyRow, _ req: NormalizedRequest, _ onProgress: @escaping @Sendable ([String: Any]) -> Void) async throws -> [String: Any] {
        guard let client = makeProxyClient(proxy.url, timeoutSec: Int64(req.timeoutSec)) else { throw apiError("不支持的代理协议或 URL 非法（socks5+tls 未移植）") }
        defer { client.shutdown { _ in } }
        let allCollector = LatencyCollector()
        let totalStartMs = nowMs()
        var stepResults: [[String: Any]] = []
        var maxConcurrency = 0
        let deadline = nowMs() + req.durationSec * 1000
        var concurrency = 5
        while !Task.isCancelled && nowMs() < deadline {
            let remainMs = min(req.stepSeconds * 1000, deadline - nowMs())
            if remainMs <= 0 { break }
            let stepCollector = LatencyCollector()
            let stepStartMs = nowMs()
            let progress = startProgressTimer(0, concurrency, stepStartMs, stepCollector, onProgress)
            await runForDuration(remainMs, concurrency) { await doRequest(req.method, req.targetUrl, client, req.timeoutSec, stepCollector) }
            progress.cancel()
            let stepRes = await stepCollector.buildStepResult(nowMs() - stepStartMs, concurrency)
            stepResults.append(stepRes)
            await allCollector.merge(stepCollector)
            onProgress(["type": "step_complete", "data": stepRes])
            let errorRate = stepRes["errorRate"] as? Double ?? 0
            let p95 = stepRes["latencyP95"] as? Int ?? 0
            if errorRate > req.errorThreshold || p95 > req.latencyThreshold { break }
            maxConcurrency = concurrency
            concurrency *= 2
        }
        let finalConcurrency = maxConcurrency != 0 ? maxConcurrency : ((stepResults.first?["concurrency"] as? Int) ?? 0)
        var result = await allCollector.buildResult(nowMs() - totalStartMs, finalConcurrency)
        result["steps"] = stepResults
        result["maxConcurrency"] = maxConcurrency
        return result
    }

    // ---------- 带宽 ----------
    private static func runBandwidthMode(_ proxy: StressProxyRow, _ req: NormalizedRequest, _ onProgress: @escaping @Sendable ([String: Any]) -> Void) async throws -> [String: Any] {
        let timeoutSec = max(req.timeoutSec, 60)
        guard let client = makeProxyClient(proxy.url, timeoutSec: Int64(timeoutSec)) else { throw apiError("不支持的代理协议或 URL 非法（socks5+tls 未移植）") }
        defer { client.shutdown { _ in } }
        let collector = LatencyCollector()
        var speeds: [Double] = []
        var totalBytes = 0, totalTimeMs = 0
        let startMs = nowMs()
        var i = 0
        while i < req.bandwidthSamples && !Task.isCancelled {
            let dlStart = nowMs()
            do {
                let (bytes, timeMs) = try await downloadFull(req.bandwidthUrl, client, timeoutSec)
                await collector.recordSuccess(timeMs)
                totalBytes += bytes; totalTimeMs += timeMs
                if timeMs > 0 { speeds.append(Double(bytes * 8) / (Double(timeMs) / 1000.0) / 1_000_000.0) }
            } catch {
                if Task.isCancelled { break }
                await collector.recordError(classifyError(error), nowMs() - dlStart)
            }
            onProgress(["type": "progress", "completed": i + 1, "total": req.bandwidthSamples, "elapsedMs": nowMs() - startMs])
            i += 1
        }
        var result = await collector.buildResult(nowMs() - startMs, 1)
        if !speeds.isEmpty {
            let avg = speeds.reduce(0, +) / Double(speeds.count)
            let minS = speeds.min() ?? 0, maxS = speeds.max() ?? 0
            let variance = speeds.reduce(0) { $0 + ($1 - avg) * ($1 - avg) } / Double(speeds.count)
            result["bandwidth"] = [
                "downloadBytes": totalBytes, "downloadTimeMs": totalTimeMs,
                "speedBytesPerSec": totalTimeMs > 0 ? Int(Double(totalBytes * 1000) / Double(totalTimeMs)) : 0,
                "speedMbps": round2(avg), "samples": speeds.count,
                "speedMinMbps": round2(minS), "speedMaxMbps": round2(maxS), "speedAvgMbps": round2(avg),
                "speedStdDevMbps": round2(variance.squareRoot()),
            ]
        }
        return result
    }

    // ---------- SOCKS 诊断（knownGap：仅 HTTP 层 IP 轮转，握手拆分/DNS/长连接/复用未移植） ----------
    private static func runSocksDiagMode(_ proxy: StressProxyRow, _ req: NormalizedRequest, _ onProgress: @escaping @Sendable ([String: Any]) -> Void) async throws -> [String: Any] {
        let scheme = (URLComponents(string: proxy.url)?.scheme ?? "").lowercased()
        if scheme != "socks5" && scheme != "socks5h" && scheme != "socks5+tls" {
            throw apiError("SOCKS 诊断仅支持 SOCKS5/SOCKS5h/SOCKS5+TLS 代理，当前协议: \(scheme)")
        }
        let startMs = nowMs()
        onProgress(["type": "progress", "completed": 1, "total": 2, "elapsedMs": nowMs() - startMs, "data": ["phase": "IP 轮转检测"]])
        var ipRotation: [String: Any]? = nil
        if !Task.isCancelled, let client = makeProxyClient(proxy.url, timeoutSec: 10) {
            defer { client.shutdown { _ in } }
            var ipDist: [String: Int] = [:]
            var samples = 0
            var i = 0
            while i < req.socksSamples * 2 && !Task.isCancelled {
                if let body = try? await httpGetBody("http://ip-api.com/json/?fields=query", client, 10),
                   let obj = (try? JSONSerialization.jsonObject(with: Data(body.utf8))) as? [String: Any],
                   let q = obj["query"] as? String {
                    ipDist[q, default: 0] += 1; samples += 1
                }
                try? await Task.sleep(nanoseconds: 200_000_000)
                i += 1
            }
            ipRotation = ["uniqueIps": Array(ipDist.keys), "ipCount": ipDist.count, "ipDist": ipDist, "samples": samples]
        }
        onProgress(["type": "progress", "completed": 2, "total": 2, "elapsedMs": nowMs() - startMs, "data": ["phase": "完成"]])
        return [
            "durationMs": nowMs() - startMs, "concurrency": 0, "totalRequests": 0, "successCount": 0, "failCount": 0,
            "errorRate": 0, "latencyMin": 0, "latencyAvg": 0, "latencyP50": 0, "latencyP95": 0, "latencyP99": 0,
            "latencyMax": 0, "latencyStdDev": 0, "rps": 0, "errorBreakdown": [String: Int](),
            "socksDiag": [
                "handshakeBreakdown": NSNull(), "ipRotation": ipRotation.map { $0 as Any } ?? NSNull(), "dnsLeak": NSNull(),
                "keepAlive": NSNull(), "reuseTest": NSNull(),
                "note": "swift 后端仅做 HTTP 层 IP 轮转检测，握手拆分/DNS 泄漏/长连接/复用测量为 knownGap（转发热路径专用，未移植）",
            ],
        ]
    }

    // ========== 进度定时器 ==========

    private static func startProgressTimer(_ total: Int, _ concurrency: Int, _ startMs: Int, _ collector: LatencyCollector, _ onProgress: @escaping @Sendable ([String: Any]) -> Void) -> Task<Void, Never> {
        Task.detached {
            while !Task.isCancelled {
                try? await Task.sleep(nanoseconds: 1_000_000_000)
                if Task.isCancelled { break }
                let snap = await collector.snapshot(startMs, total, concurrency)
                onProgress(snap)
            }
        }
    }

    // ========== 并发运行器 ==========

    private static func runConcurrent(_ count: Int, _ concurrency: Int, _ fn: @escaping @Sendable () async -> Void) async {
        let counter = Counter()
        await withTaskGroup(of: Void.self) { group in
            for _ in 0..<min(concurrency, max(count, 1)) {
                group.addTask {
                    while !Task.isCancelled, await counter.next() <= count { await fn() }
                }
            }
            await group.waitForAll()
        }
    }

    private static func runForDuration(_ durationMs: Int, _ concurrency: Int, _ fn: @escaping @Sendable () async -> Void) async {
        let deadline = nowMs() + durationMs
        await withTaskGroup(of: Void.self) { group in
            for _ in 0..<concurrency {
                group.addTask {
                    while !Task.isCancelled, nowMs() < deadline { await fn() }
                }
            }
            await group.waitForAll()
        }
    }

    // ========== HTTP 请求（经代理） ==========

    private static func doRequest(_ method: String, _ url: String, _ client: HTTPClient, _ timeoutSec: Int, _ collector: LatencyCollector) async {
        let start = nowMs()
        do {
            var r = HTTPClientRequest(url: url)
            r.method = HTTPMethod(rawValue: method)
            let res = try await client.execute(r, timeout: .seconds(Int64(timeoutSec)))
            // drain body 以释放连接
            _ = try? await res.body.collect(upTo: 4 << 20)
            let latency = nowMs() - start
            let code = Int(res.status.code)
            if code >= 200 && code < 400 { await collector.recordSuccess(latency) }
            else { await collector.recordError("http_\(code)", latency) }
        } catch {
            if Task.isCancelled { return }
            await collector.recordError(classifyError(error), nowMs() - start)
        }
    }

    private static func httpGetBody(_ url: String, _ client: HTTPClient, _ timeoutSec: Int) async throws -> String {
        var r = HTTPClientRequest(url: url)
        r.method = .GET
        let res = try await client.execute(r, timeout: .seconds(Int64(timeoutSec)))
        let buf = try await res.body.collect(upTo: 4 << 20)
        return String(buffer: buf)
    }

    private static func downloadFull(_ url: String, _ client: HTTPClient, _ timeoutSec: Int) async throws -> (bytes: Int, timeMs: Int) {
        let start = nowMs()
        var r = HTTPClientRequest(url: url)
        r.method = .GET
        let res = try await client.execute(r, timeout: .seconds(Int64(timeoutSec)))
        var total = 0
        for try await chunk in res.body { total += chunk.readableBytes }
        return (total, nowMs() - start)
    }

    // 构建经代理的 HTTPClient（http/https → HTTP 代理；socks5/socks5h → SOCKS5；socks5+tls → nil knownGap）
    private static func makeProxyClient(_ proxyUrl: String, timeoutSec: Int64) -> HTTPClient? {
        guard let comps = URLComponents(string: proxyUrl), let host = comps.host, let port = comps.port else { return nil }
        let scheme = (comps.scheme ?? "").lowercased()
        var config = HTTPClient.Configuration()
        config.timeout = HTTPClient.Configuration.Timeout(connect: .seconds(timeoutSec), read: .seconds(timeoutSec))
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
            return nil
        }
        return HTTPClient(eventLoopGroupProvider: .singleton, configuration: config)
    }

    private static func classifyError(_ err: Error) -> String {
        let msg = String(describing: err).lowercased()
        if msg.contains("timeout") || msg.contains("deadline") { return "timeout" }
        if msg.contains("refused") { return "conn_refused" }
        if msg.contains("socks") { return "socks_error" }
        if msg.contains("tls") || msg.contains("certificate") || msg.contains("x509") { return "tls_error" }
        if msg.contains("notfound") || msg.contains("no such host") || msg.contains("resolve") { return "dns_error" }
        if msg.contains("reset") || msg.contains("broken pipe") || msg.contains("eof") { return "conn_reset" }
        return "other"
    }

    // ========== 内部行查询 ==========

    struct StressProxyRow: Content {
        var id: Int; var name: String; var url: String
    }

    private static func proxyRow(_ sql: SQLDatabase, id: Int) async throws -> StressProxyRow? {
        try await sql.raw("SELECT id, name, url FROM biz_proxy WHERE id = \(bind: id)\(ProxyTenant.and()) LIMIT 1").first(decoding: StressProxyRow.self)
    }
}

// ========== 本地任务注册表（跨 worker 停止信号据此取消运行中的 Task） ==========

actor StressTaskRegistry {
    static let shared = StressTaskRegistry()
    private var tasks: [String: Task<Void, Never>] = [:]

    func register(_ taskId: String, task: Task<Void, Never>) { tasks[taskId] = task }
    func unregister(_ taskId: String) { tasks[taskId] = nil }

    // 取消本地运行的任务；返回是否命中（用于 stopTask 判断是否需发跨 worker 信号）
    func cancel(_ taskId: String) -> Bool {
        guard let t = tasks[taskId] else { return false }
        t.cancel()
        return true
    }
}

// 跨 worker 停止信号：不用全局 psubscribe——改为每个运行中的任务在 startTask 里 subscribe 自己的
// stopChannel，finalize 时 unsubscribe。这样订阅严格限定在「运行该任务的 worker」，与 NestJS 语义一致。

// ========== 延迟收集器（actor 线程安全） ==========

actor LatencyCollector {
    private var latencies: [Int] = []
    private var successCount = 0
    private var failCount = 0
    private var errorBreakdown: [String: Int] = [:]

    func recordSuccess(_ latencyMs: Int) { latencies.append(latencyMs); successCount += 1 }
    func recordError(_ errType: String, _ latencyMs: Int) {
        if latencyMs > 0 { latencies.append(latencyMs) }
        failCount += 1
        errorBreakdown[errType, default: 0] += 1
    }
    func merge(_ other: LatencyCollector) async {
        let (ls, sc, fc, eb) = await other.export()
        latencies.append(contentsOf: ls); successCount += sc; failCount += fc
        for (k, v) in eb { errorBreakdown[k, default: 0] += v }
    }
    func export() -> ([Int], Int, Int, [String: Int]) { (latencies, successCount, failCount, errorBreakdown) }

    func snapshot(_ startMs: Int, _ total: Int, _ concurrency: Int) -> [String: Any] {
        let completed = successCount + failCount
        let elapsedSec = Double(nowMs() - startMs) / 1000.0
        let rps = elapsedSec > 0 ? Double(completed) / elapsedSec : 0
        let errorRate = completed > 0 ? Double(failCount) / Double(completed) * 100 : 0
        var avgLatency = 0, p95 = 0
        if !latencies.isEmpty {
            let sorted = latencies.sorted()
            avgLatency = Int((sorted.reduce(0, +)) / sorted.count)
            p95 = sorted[percentileIndex(sorted.count, 95)]
        }
        return [
            "type": "progress", "completed": completed, "total": total,
            "rps": round2(rps), "errorRate": round2(errorRate),
            "latencyAvg": avgLatency, "latencyP95": p95,
            "concurrency": concurrency, "elapsedMs": nowMs() - startMs,
        ]
    }

    func buildResult(_ elapsedMs: Int, _ concurrency: Int) -> [String: Any] {
        let total = successCount + failCount
        let errorRate = total > 0 ? Double(failCount) / Double(total) * 100 : 0
        let s = computeLatencyStats(latencies)
        let rps = elapsedMs > 0 ? Double(total) / Double(elapsedMs) * 1000 : 0
        return [
            "durationMs": elapsedMs, "concurrency": concurrency,
            "totalRequests": total, "successCount": successCount, "failCount": failCount,
            "errorRate": round2(errorRate),
            "latencyMin": s.min, "latencyAvg": s.avg, "latencyP50": s.p50,
            "latencyP95": s.p95, "latencyP99": s.p99, "latencyMax": s.max,
            "latencyStdDev": round2(s.stdDev), "rps": round2(rps),
            "errorBreakdown": errorBreakdown,
        ]
    }

    func buildStepResult(_ elapsedMs: Int, _ concurrency: Int) -> [String: Any] {
        let total = successCount + failCount
        let errorRate = total > 0 ? Double(failCount) / Double(total) * 100 : 0
        let s = computeLatencyStats(latencies)
        let rps = elapsedMs > 0 ? Double(total) / Double(elapsedMs) * 1000 : 0
        return [
            "concurrency": concurrency, "durationMs": elapsedMs,
            "totalRequests": total, "successCount": successCount, "failCount": failCount,
            "errorRate": round2(errorRate),
            "latencyAvg": s.avg, "latencyP50": s.p50, "latencyP95": s.p95,
            "latencyP99": s.p99, "latencyMax": s.max, "latencyStdDev": round2(s.stdDev),
            "rps": round2(rps), "errorBreakdown": errorBreakdown,
        ]
    }
}

// 计数器（runConcurrent 用：原子取下一序号）
actor Counter {
    private var n = 0
    func next() -> Int { n += 1; return n }
}

// ========== 工具函数 ==========

private func nowMs() -> Int { Int(Date().timeIntervalSince1970 * 1000) }
private func round2(_ n: Double) -> Double { (n * 100).rounded() / 100 }

private func percentileIndex(_ n: Int, _ p: Int) -> Int {
    let idx = (n * p) / 100 - 1
    if idx < 0 { return 0 }
    if idx >= n { return n - 1 }
    return idx
}

private struct LatencyStats { var min = 0; var avg = 0; var p50 = 0; var p95 = 0; var p99 = 0; var max = 0; var stdDev = 0.0 }

private func computeLatencyStats(_ latencies: [Int]) -> LatencyStats {
    if latencies.isEmpty { return LatencyStats() }
    let sorted = latencies.sorted()
    let n = sorted.count
    let avg = sorted.reduce(0, +) / n
    let variance = sorted.reduce(0.0) { $0 + Double($1 - avg) * Double($1 - avg) } / Double(n)
    return LatencyStats(min: sorted[0], avg: avg, p50: sorted[percentileIndex(n, 50)], p95: sorted[percentileIndex(n, 95)], p99: sorted[percentileIndex(n, 99)], max: sorted[n - 1], stdDev: variance.squareRoot())
}

// [String: Any] → JSON 字符串（AnyCodable 桥接，保持 camelCase 契约）
private func jsonString(_ obj: [String: Any]) -> String {
    (try? JSONSerialization.data(withJSONObject: obj)).flatMap { String(data: $0, encoding: .utf8) } ?? "{}"
}

private func randomHex(_ bytes: Int) -> String {
    (0..<bytes).map { _ in String(format: "%02x", Int.random(in: 0...255)) }.joined()
}
