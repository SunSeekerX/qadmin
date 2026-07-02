import Foundation
import Redis
import Vapor

// API 日志清理 cron（对齐 NestJS ApiLogCleanupJob，每天 02:00 业务时区）。
// 后台 Task 每 60s tick，到点抢 tracker 锁（qadmin:lock:cron:tracker:infra.apiLogCleanup）跨后端恰好执行一次。
// 访问日志保留 API_ACCESS_LOG_RETENTION_DAYS(默认7)，错误日志 API_ERROR_LOG_RETENTION_DAYS(默认30)，0=关闭清理。
struct ApiLogCleanupLifecycle: LifecycleHandler {
    func didBoot(_ application: Application) throws {
        ApiLogCleanupCron.shared.start(application)
    }
    func shutdown(_ application: Application) {
        ApiLogCleanupCron.shared.stop()
    }
}

final class ApiLogCleanupCron: @unchecked Sendable {
    static let shared = ApiLogCleanupCron()
    private var task: Task<Void, Never>?
    private init() {}

    func start(_ app: Application) {
        task = Task { [weak self] in
            let now = Date().timeIntervalSince1970
            let wait = 60.0 - now.truncatingRemainder(dividingBy: 60.0)
            try? await Task.sleep(nanoseconds: UInt64(wait * 1_000_000_000))
            while !Task.isCancelled {
                guard let self else { return }
                await self.tick(app)
                try? await Task.sleep(nanoseconds: 60 * 1_000_000_000)
            }
        }
        app.logger.info("[apiLog] API 日志清理 cron 已启动")
    }

    func stop() { task?.cancel(); task = nil }

    // 每天业务时区 02:00 触发（按业务时区算日界，对齐 NestJS @Cron timeZone）
    private func tick(_ app: Application) async {
        var cal = Calendar(identifier: .gregorian)
        cal.timeZone = TimeZone(identifier: Env.shared.bizTimezone) ?? TimeZone(identifier: "UTC")!
        let comps = cal.dateComponents([.hour, .minute], from: Date())
        guard comps.hour == 2 && comps.minute == 0 else { return }
        await runLocked(app, name: "infra.apiLogCleanup") {
            let accessDays = Env.shared.apiAccessLogRetentionDays
            let errorDays = Env.shared.apiErrorLogRetentionDays
            app.logger.debug("[apiLogCleanup] start accessDays=\(accessDays) errorDays=\(errorDays)")
            if accessDays > 0 {
                let deleted = try await ApiLogService.cleanAccessBefore(app.sql, cutoff: utcStringDaysAgo(accessDays))
                app.logger.info("[apiLogCleanup] access deleted=\(deleted)")
            }
            if errorDays > 0 {
                let deleted = try await ApiLogService.cleanErrorBefore(app.sql, cutoff: utcStringDaysAgo(errorDays))
                app.logger.info("[apiLogCleanup] error deleted=\(deleted)")
            }
        }
    }

    // cron tracker 锁（跨后端契约；TTL 2min，同一分钟窗口触发故恰好执行一次）
    private func runLocked(_ app: Application, name: String, _ fn: () async throws -> Void) async {
        let key = "qadmin:lock:cron:tracker:\(name)"
        do {
            let token = UUID().uuidString
            let result = try await app.redis.set(RedisKey(key), to: token, onCondition: .keyDoesNotExist, expiration: .milliseconds(120_000)).get()
            guard case .ok = result else { return }
            try await fn()
        } catch {
            app.logger.report(error: error)
        }
    }
}
