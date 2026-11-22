import Foundation
import MySQLKit
import NIOSSL
import Redis
import Vapor

// 应用 bootstrap：进程 TZ 强制 UTC、连接 MySQL/Redis、注册中间件、挂 worker 生命周期、注册路由。
// 对齐 NestJS main.ts + C# Program.cs 的装配职责。
public func configure(_ app: Application) throws {
    let env = Env.shared

    // 进程 TZ 强制 UTC（DB 存 UTC；业务时区仅用于显示/日界）
    setenv("TZ", "UTC", 1)

    app.http.server.configuration.port = env.serverPort
    app.http.server.configuration.hostname = "0.0.0.0"

    // ===== MySQL 连接池（MySQLKit + SQLKit raw SQL，无 Fluent） =====
    var tls = TLSConfiguration.makeClientConfiguration()
    tls.certificateVerification = .none
    let mysqlConfig = MySQLConfiguration(
        hostname: env.dbHost,
        port: env.dbPort,
        username: env.dbUser,
        password: env.dbPassword,
        database: env.dbDatabase,
        tlsConfiguration: nil   // dev 内网不启用 TLS（对齐 C# SslMode=None）
    )
    let pool = EventLoopGroupConnectionPool(
        source: MySQLConnectionSource(configuration: mysqlConfig),
        on: app.eventLoopGroup
    )
    app.mysqlPool = pool

    // ===== Redis（RediStack） =====
    app.redis.configuration = try RedisConfiguration(
        hostname: env.redisHost,
        port: env.redisPort,
        password: env.redisPassword.isEmpty ? nil : env.redisPassword,
        database: env.redisDb
    )

    // ===== 中间件管线 =====
    app.middleware = .init()  // 清掉默认 ErrorMiddleware，用自定义信封
    app.middleware.use(EnvelopeErrorMiddleware())
    app.middleware.use(FrontendPerformanceCors())
    // API 访问日志：挂在信封中间件之后，能捕获 handler 抛出的 BizError 推导 code/msg（fire-and-forget 落库）
    if !env.frontendFixtureEnabled { app.middleware.use(ApiAccessLogMiddleware()) }
    // CORS：dev 反射任意 Origin，非 dev 用 CORS_ORIGINS 白名单
    let corsConfig = CORSMiddleware.Configuration(
        allowedOrigin: env.isDev ? .all : .any(env.corsOrigins),
        allowedMethods: [.GET, .POST, .PUT, .DELETE, .PATCH, .OPTIONS],
        allowedHeaders: [.accept, .authorization, .contentType, .origin, "tenant-id", "Accept-Language"]
    )
    app.middleware.use(CORSMiddleware(configuration: corsConfig))
    // /upload 静态托管（用户态上传文件，nosniff + CSP sandbox），放路由前拦截
    app.middleware.use(StaticUploadMiddleware())

    // JSON 编码：日期用 ISO8601（对齐前端 luxon 解析）
    let encoder = JSONEncoder()
    encoder.dateEncodingStrategy = .iso8601
    let decoder = JSONDecoder()
    decoder.dateDecodingStrategy = .iso8601
    ContentConfiguration.global.use(encoder: encoder, for: .json)
    ContentConfiguration.global.use(decoder: decoder, for: .json)

    if env.frontendFixtureEnabled {
        if env.frontendFixtureBackground { app.lifecycle.use(FrontendPerformanceLifecycle()) }
        app.lifecycle.use(MySQLPoolShutdown())
        try routes(app)
        return
    }

    // ===== Worker 注册（跨语言协同契约） =====
    let registry = WorkerRegistry(app: app)
    app.workerRegistry = registry
    app.lifecycle.use(WorkerLifecycle(registry: registry))

    // ===== Cron 调度（后台 Task 每 60s tick，分钟桶锁跨后端恰好执行一次） =====
    app.lifecycle.use(JobSchedulerLifecycle())
    app.lifecycle.use(FrontendPerformanceLifecycle())

    // ===== 资源趋势采集 cron（表大小 6h / Redis 内存 1h，分钟桶抢锁去重） =====
    app.lifecycle.use(ResourceCronLifecycle())

    // ===== CPU 采样指令总线订阅（swift 不支持采样，仅参与总线写回不支持说明） =====
    app.lifecycle.use(DiagProfileBusLifecycle())

    // ===== API 日志清理 cron（每天业务时区 02:00，分钟桶抢锁跨后端去重） =====
    app.lifecycle.use(ApiLogCleanupLifecycle())

    // ===== 代理健康检查 cron（每 2 分钟，healthCheckLock leader 选举跨后端恰好一个实例执行，cronEnabled 门控） =====
    app.lifecycle.use(ProxyHealthCronLifecycle())

    // 关停时释放 MySQL 池
    app.lifecycle.use(MySQLPoolShutdown())

    // ===== 路由 =====
    try routes(app)

    // 启动 Banner（对齐 llysc/Go/Rust 多行彩色格式）
    let pid = ProcessInfo.processInfo.processIdentifier
    let localIp = getLocalIp()
    let prefix = env.apiGlobalPrefix
    let bizTime = BizTime.formatBizTime()
    print("")
    print("     \u{001b}[36m[PID \(pid)] App running at:\u{001b}[0m")
    print("     - APP_ENV:  \u{001b}[32m\(env.appEnv)\u{001b}[0m")
    print("     - Locale:   \u{001b}[32m\(Date())\u{001b}[0m")
    print("     - 业务时区: \u{001b}[33m\(bizTime)\u{001b}[0m")
    print("     - Local:    \u{001b}[32mhttp://localhost:\(env.serverPort)\(prefix)/\u{001b}[0m")
    print("     - Network:  \u{001b}[32mhttp://\(localIp):\(env.serverPort)\(prefix)/\u{001b}[0m")
    print("")
}

// MySQL 池优雅关停
struct MySQLPoolShutdown: LifecycleHandler {
    func shutdown(_ application: Application) {
        try? application.mysqlPool?.syncShutdownGracefully()
    }
}

private func getLocalIp() -> String {
    var ifaddr: UnsafeMutablePointer<ifaddrs>?
    guard getifaddrs(&ifaddr) == 0, let firstAddr = ifaddr else { return "127.0.0.1" }
    defer { freeifaddrs(ifaddr) }
    for ptr in sequence(first: firstAddr, next: { $0.pointee.ifa_next }) {
        guard let addr = ptr.pointee.ifa_addr else { continue }
        let sa = addr.pointee
        guard sa.sa_family == UInt8(AF_INET) else { continue }
        var hostname = [CChar](repeating: 0, count: Int(NI_MAXHOST))
        getnameinfo(addr, socklen_t(MemoryLayout<sockaddr_in>.size), &hostname, socklen_t(hostname.count), nil, 0, NI_NUMERICHOST)
        let ip = String(cString: hostname)
        if ip != "127.0.0.1" && !ip.hasPrefix("169.254") { return ip }
    }
    return "127.0.0.1"
}
