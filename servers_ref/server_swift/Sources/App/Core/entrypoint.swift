import Vapor

// 进程入口。加载 .env.<APP_ENV> → 构建 Application → configure → run。
@main
enum Entrypoint {
    static func main() async throws {
        let env = try Environment.detect()
        // 统一日志格式（对齐各后端）：自定义 sink，替换默认 StreamLogHandler。级别由 LOG_LEVEL 决定（见 NestLogHandler）
        LoggingSystem.bootstrap { label in NestLogHandler(label: label) }

        let app = try await Application.make(env)
        do {
            try configure(app)
        } catch {
            app.logger.report(error: error)
            try? await app.asyncShutdown()
            throw error
        }
        try await app.execute()
        try await app.asyncShutdown()
    }
}
