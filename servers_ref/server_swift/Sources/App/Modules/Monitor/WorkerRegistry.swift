import Foundation
import Redis
import Vapor

// Worker 注册（跨语言协同契约，对齐 Go/Rust/C# WorkerRegistry）。
//   - qadmin:workers Hash: field=workerId, value=JSON{lang,pid,hostname,startedAt,lastHeartbeat}
//   - workerId = "swift_{hostname}_{pid}"，lang="swift"
//   - 心跳 qadmin:worker:{id}:heartbeat = "1" PX30000，每 10s 续；存活=心跳 key 在
//   - 关停 HDEL + DEL 心跳
// 用 Vapor LifecycleHandler 注册/注销，后台 Task 每 10s 续心跳。
final class WorkerRegistry: @unchecked Sendable {
    static let lang = "swift"
    let workerId: String
    let hostname: String
    let pid: Int
    let startedAt: String

    private let app: Application
    private var heartbeatTask: Task<Void, Never>?

    init(app: Application) {
        self.app = app
        self.hostname = ProcessInfo.processInfo.hostName
        self.pid = Int(ProcessInfo.processInfo.processIdentifier)
        self.workerId = "\(WorkerRegistry.lang)_\(hostname)_\(pid)"
        let fmt = ISO8601DateFormatter()
        fmt.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
        self.startedAt = fmt.string(from: Date())
    }

    private var redis: RedisClient { app.redis }

    func register() async {
        do {
            try await writeWorkerHash(withHeartbeat: false)
            try await heartbeat()
            app.logger.info("Worker 注册完成: \(workerId)")
        } catch {
            // 注册失败不阻塞启动（对齐 C# 心跳 try/catch 打印堆栈）
            app.logger.report(error: error)
        }
    }

    func heartbeat() async throws {
        _ = try await redis.set(
            RedisKey(RedisKeys.workerHeartbeat(workerId)), to: "1",
            onCondition: .none, expiration: .milliseconds(RedisKeyTTL.workerHeartbeatMs)
        ).get()
        try await writeWorkerHash(withHeartbeat: true)
    }

    func deregister() async {
        do {
            _ = try await redis.hdel(workerId, from: RedisKey(RedisKeys.workers)).get()
            _ = try await redis.delete([
                RedisKey(RedisKeys.workerHeartbeat(workerId)),
                RedisKey(RedisKeys.workerSnapshot(workerId, "process")),
            ]).get()
            app.logger.info("Worker 注销完成: \(workerId)")
        } catch {
            app.logger.report(error: error)
        }
    }

    // 启动后台心跳循环（每 10s）
    func startHeartbeatLoop() {
        heartbeatTask = Task { [weak self] in
            while !Task.isCancelled {
                try? await Task.sleep(nanoseconds: 10 * 1_000_000_000)
                guard let self else { return }
                do { try await self.heartbeat() }
                catch { self.app.logger.report(error: error) }
            }
        }
    }

    func stopHeartbeatLoop() {
        heartbeatTask?.cancel()
        heartbeatTask = nil
    }

    private func writeWorkerHash(withHeartbeat: Bool) async throws {
        var dict: [String: Any] = [
            "lang": WorkerRegistry.lang,
            "pid": pid,
            "hostname": hostname,
            "startedAt": startedAt,
        ]
        if withHeartbeat {
            let fmt = ISO8601DateFormatter()
            fmt.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
            dict["lastHeartbeat"] = fmt.string(from: Date())
        }
        let data = try JSONSerialization.data(withJSONObject: dict)
        let json = String(data: data, encoding: .utf8) ?? "{}"
        _ = try await redis.hset(workerId, to: json, in: RedisKey(RedisKeys.workers)).get()
    }
}

// Vapor 生命周期：启动注册 + 起心跳循环，关停注销
struct WorkerLifecycle: LifecycleHandler {
    let registry: WorkerRegistry

    func didBoot(_ application: Application) throws {
        Task {
            await registry.register()
            registry.startHeartbeatLoop()
        }
    }

    func shutdown(_ application: Application) {
        registry.stopHeartbeatLoop()
        // 同步等待注销完成
        let sem = DispatchSemaphore(value: 0)
        Task {
            await registry.deregister()
            sem.signal()
        }
        sem.wait()
    }
}

extension Application {
    private struct WorkerRegistryKey: StorageKey { typealias Value = WorkerRegistry }
    var workerRegistry: WorkerRegistry? {
        get { storage[WorkerRegistryKey.self] }
        set { storage[WorkerRegistryKey.self] = newValue }
    }
}
