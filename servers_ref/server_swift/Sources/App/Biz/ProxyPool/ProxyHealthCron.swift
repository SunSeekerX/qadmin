import Foundation
import Vapor

// 代理健康检查 cron（对齐 NestJS proxy_health.service.ts @Cron('0 */2 * * * *')，每 2 分钟一次）。
// 后台 Task 每 60s tick，偶数分钟触发；cronCheckAll 内部抢 healthCheckLock(leader 选举) 跨后端恰好一个实例执行，
// 受 biz_proxy_config.health_check.cronEnabled 门控。
struct ProxyHealthCronLifecycle: LifecycleHandler {
    func didBoot(_ application: Application) throws {
        ProxyHealthCron.shared.start(application)
    }
    func shutdown(_ application: Application) {
        ProxyHealthCron.shared.stop()
    }
}

final class ProxyHealthCron: @unchecked Sendable {
    static let shared = ProxyHealthCron()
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
        app.logger.info("[proxyHealth] 代理健康检查 cron 已启动")
    }

    func stop() { task?.cancel(); task = nil }

    // 每偶数分钟触发（对齐 '0 */2 * * * *'）；leader 锁 + cronEnabled 门控在 cronCheckAll 内部
    private func tick(_ app: Application) async {
        var cal = Calendar(identifier: .gregorian)
        cal.timeZone = TimeZone(identifier: "UTC")!
        let minute = cal.dateComponents([.minute], from: Date()).minute ?? 0
        guard minute % 2 == 0 else { return }
        await ProxyHealthService.cronCheckAll(app)
    }
}
