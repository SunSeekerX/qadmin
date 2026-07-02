import Foundation
import Redis
import Vapor

// CPU 采样指令总线（跨 worker，对齐 NestJS mon_diag_profile_bus.service.ts）。
// PROFILEABLE_LANGS = [nestjs, go, rust]——swift 不在其列：订阅 qadmin:diag:profile:cmd，
// 收到针对本端的指令时因不支持采样而写回 {workerId,lang,error:"swift 暂不支持采样"} 到结果 key；
// dispatch 时对非 profileable lang 直接返回不支持，不真正实现 CPU profiling。
enum MonDiagProfileBus {
    static let profileableLangs: Set<String> = ["nestjs", "go", "rust"]

    // ========== 订阅端（后台 Task，对齐 NestJS onModuleInit subscribe）==========

    static func subscribe(_ app: Application) {
        let channel = RedisChannelName(RedisKeys.diagProfileCmdChannel)
        app.redis.subscribe(to: channel, messageReceiver: { _, message in
            guard let json = message.string else { return }
            handleCommand(app, json)
        }).whenComplete { result in
            switch result {
            case .success: app.logger.info("[diag] CPU 采样指令总线已订阅")
            case .failure(let e): app.logger.report(error: e)
            }
        }
    }

    // 收到指令：仅响应 targets 含本 workerId 的；swift 不支持采样，写回 error 结果
    private static func handleCommand(_ app: Application, _ json: String) {
        guard let data = json.data(using: .utf8),
              let cmd = try? JSONDecoder().decode(ProfileCmd.self, from: data) else { return }
        let myId = MonDiagnosticsService.workerId()
        guard cmd.targets.contains(myId) else { return }
        let result: [String: Any] = [
            "workerId": myId,
            "lang": MonDiagnosticsService.lang,
            "pid": Int(ProcessInfo.processInfo.processIdentifier),
            "error": "\(MonDiagnosticsService.lang) 暂不支持采样",
        ]
        let payload = (try? JSONSerialization.data(withJSONObject: result)).flatMap { String(data: $0, encoding: .utf8) } ?? "{}"
        let key = RedisKeys.diagProfileResult(cmd.requestId, myId)
        app.redis.set(RedisKey(key), to: payload, onCondition: .none, expiration: .seconds(RedisKeyTTL.diagProfileResultSec))
            .whenFailure { app.logger.report(error: $0) }
    }

    // ========== 发起端（API：dispatch / listWorkers）==========

    static func listWorkers(_ redis: RedisClient) async throws -> [WorkerInfoVO] {
        try await WorkerQueryService.workerList(redis)
    }

    // 采样分发：本端(target=nil)不支持直接返回不支持；'all' 聚合所有在线 worker；指定 worker 校验 profileable
    static func dispatch(_ redis: RedisClient, target: String?, seconds: Int, top: Int, raw: Bool) async throws -> AnyCodable {
        guard let target else {
            // 本端 = swift，不支持采样
            return MonDiagnosticsService.cpuProfileUnsupported()
        }
        let workers = try await WorkerQueryService.workerList(redis)

        if target == "all" {
            let profileable = workers.filter { profileableLangs.contains($0.lang) }
            let requestId = "\(MonDiagnosticsService.workerId())_\(randomHex(8))"
            if !profileable.isEmpty {
                try await publishCommand(redis, requestId: requestId, targets: profileable.map { $0.id }, seconds: seconds, top: top, raw: raw)
            }
            var results: [Any] = []
            for worker in workers {
                if profileableLangs.contains(worker.lang) {
                    let r = await awaitResult(redis, requestId: requestId, workerId: worker.id, seconds: seconds)
                    results.append(r.value)
                } else {
                    results.append(["workerId": worker.id, "lang": worker.lang, "error": "\(worker.lang) 暂不支持采样"] as [String: Any])
                }
            }
            return AnyCodable(["results": results] as [String: Any])
        }

        guard let targetWorker = workers.first(where: { $0.id == target }) else {
            return AnyCodable(["workerId": target, "error": "worker 不在线"] as [String: Any])
        }
        if !profileableLangs.contains(targetWorker.lang) {
            return AnyCodable(["workerId": target, "lang": targetWorker.lang, "error": "\(targetWorker.lang) 暂不支持采样"] as [String: Any])
        }
        let requestId = "\(MonDiagnosticsService.workerId())_\(randomHex(8))"
        try await publishCommand(redis, requestId: requestId, targets: [target], seconds: seconds, top: top, raw: raw)
        return await awaitResult(redis, requestId: requestId, workerId: target, seconds: seconds)
    }

    private static func publishCommand(_ redis: RedisClient, requestId: String, targets: [String], seconds: Int, top: Int, raw: Bool) async throws {
        let cmd: [String: Any] = ["requestId": requestId, "targets": targets, "seconds": seconds, "top": top, "raw": raw, "wid": MonDiagnosticsService.workerId()]
        let payload = (try? JSONSerialization.data(withJSONObject: cmd)).flatMap { String(data: $0, encoding: .utf8) } ?? "{}"
        _ = try await redis.send(command: "PUBLISH", with: [RESPValue(from: RedisKeys.diagProfileCmdChannel), RESPValue(from: payload)]).get()
    }

    // 轮询结果 key（最长 seconds + 10s），取回后删除
    private static func awaitResult(_ redis: RedisClient, requestId: String, workerId: String, seconds: Int) async -> AnyCodable {
        let key = RedisKeys.diagProfileResult(requestId, workerId)
        let deadline = Date().timeIntervalSince1970 + Double(seconds) + 10
        while Date().timeIntervalSince1970 < deadline {
            if let json = try? await redis.get(RedisKey(key), as: String.self).get(),
               let data = json.data(using: .utf8), let parsed = try? JSONDecoder().decode(AnyCodable.self, from: data) {
                _ = try? await redis.delete([RedisKey(key)]).get()
                return parsed
            }
            try? await Task.sleep(nanoseconds: 250_000_000)
        }
        return AnyCodable(["workerId": workerId, "error": "worker 未响应（可能离线、繁忙或不支持采样）"] as [String: Any])
    }

    private static func randomHex(_ bytes: Int) -> String {
        (0..<bytes).map { _ in String(format: "%02x", Int.random(in: 0...255)) }.joined()
    }
}

// 采样指令 JSON（跨语言契约）
private struct ProfileCmd: Codable {
    var requestId: String
    var targets: [String]
    var seconds: Int?
    var top: Int?
    var raw: Bool?
    var wid: String?
}

// 总线订阅生命周期：启动后订阅 cmd 频道
struct DiagProfileBusLifecycle: LifecycleHandler {
    func didBoot(_ application: Application) throws {
        MonDiagProfileBus.subscribe(application)
    }
}
