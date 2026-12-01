import Vapor

// 路由注册。所有业务端点挂在 API_GLOBAL_PREFIX 下（与 NestJS 部署一致）。
// 根路径健康检查免前缀、免鉴权。
func routes(_ app: Application) throws {
    if Env.shared.frontendFixtureEnabled { try FrontendPerformanceFixture.routes(app); return }
    let jwt = JWTHelper()

    // 根健康检查
    app.get { _ async -> HealthResponse in
        HealthResponse(code: 200, msg: "Ok", serverTime: ISO8601DateFormatter().string(from: Date()))
    }

    // 业务端点挂前缀（prefix 为空时挂根）
    let prefix = Env.shared.apiGlobalPrefix
    let group: RoutesBuilder
    if prefix.isEmpty {
        group = app
    } else {
        // 去掉前导 '/'，按 path 段挂载
        let segments = prefix.split(separator: "/").map(String.init)
        group = app.grouped(segments.map { PathComponent(stringLiteral: $0) })
    }
    try group.register(collection: LoginController(jwt: jwt))

    // 公开端点（免鉴权）：i18n 资源 + 租户登录前下拉/注册（对齐 NestJS @Public()）
    try group.register(collection: I18nController())
    try group.register(collection: TenantPublicController())

    // AI 诊断公开通道（monitor/diag/*）：持 X-Diag-Key 免登录，内部自校验（MON_DIAG_PUBLIC_ENABLED 开关）
    try group.register(collection: MonDiagController())
    group.on(.POST,"monitor","frontend","events",body:.collect(maxSize:"64kb"),use:FrontendPerformanceController.ingest)

    // 社交登录：含公开端点（authorize-url/login）+ 受保护端点（bind/client 等），内部自管 JWTGuard
    try group.register(collection: SocialController(jwt: jwt))

    // 批次6a 业务模块 nav/isay：含公开端点（nav/data、isay/public）+ 受保护端点，内部自管 JWTGuard（仿 SocialController）
    try group.register(collection: NavController(jwt: jwt))
    try group.register(collection: IsayController(jwt: jwt))

    // 代理池（proxy）：含公开端点（压测 SSE stress-test/stream，ticket 鉴权无 JWT）+ 受保护端点，内部自管 JWTGuard（仿 NavController）
    // 读端点无权限串、写端点 biz:proxy:add/edit/remove
    try group.register(collection: ProxyPoolController(jwt: jwt))

    // RBAC 管理端点（system/user|role|menu|dept）：先过 JWTGuard 注入登录用户，
    // 各端点再各自挂 RequiresPermissions 权限串守卫（见各 Controller boot）。
    let protected = group.grouped(JWTGuard(jwt: jwt))
    try protected.register(collection: UserController())
    try protected.register(collection: UserPrefController())
    try protected.register(collection: RoleController())
    try protected.register(collection: MenuController())
    try protected.register(collection: DeptController())

    // 通用文件上传（common/upload + common/uploads）：登录即可，无具体权限串
    try protected.register(collection: UploadController())

    // system 其余模块：config/dict/post/notice（登录 + 各端点权限串）
    try protected.register(collection: ConfigController())
    try protected.register(collection: DictController())
    try protected.register(collection: PostController())
    try protected.register(collection: NoticeController())

    // 批次3 通知类模块：mail/sms/notify/sensitive-word（登录 + 各端点权限串）
    try protected.register(collection: MailController())
    try protected.register(collection: SmsController())
    try protected.register(collection: NotifyController())
    try protected.register(collection: SensitiveWordController())

    // 批次4a monitor 核心：job+cron / online 强退 / operlog+logininfor / worker 聚合（登录 + 各端点权限串）
    try protected.register(collection: JobController())
    try protected.register(collection: OnlineController())
    try protected.register(collection: LogController())
    let workerStream = WorkerStreamFeed(sample: {
        let result = try await WorkerQueryService.allWorkerMetrics(app.redis)
        let cluster = WorkerMetricsResult(workers: result.workers.sorted { $0.id < $1.id }, metrics: result.metrics, slots: result.slots)
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.sortedKeys]
        return try encoder.encode(cluster)
    })
    app.lifecycle.use(WorkerStreamLifecycle(feed: workerStream))
    try protected.register(collection: WorkerController(streamFeed: workerStream))

    // 批次4b monitor 其余：缓存监控 / 服务资源 / 仪表盘 / 数据库自省(admin) / ClickHouse(弱依赖) / 诊断管理 / 资源趋势
    try protected.register(collection: CacheController())
    try protected.register(collection: MonServerController())
    try protected.register(collection: MonDashboardController())
    try protected.register(collection: MonDatabaseController())
    try protected.register(collection: MonClickHouseController())
    try protected.register(collection: MonDiagnosticsController())
    try protected.register(collection: MonResourceController())
    try protected.register(collection: FrontendPerformanceController())

    // 批次5 tool/gen 代码生成器 + infra（api_log 访问/错误日志 + file 文件存储）：登录 + 各端点权限串
    try protected.register(collection: GenController())
    try protected.register(collection: ApiLogController())
    try protected.register(collection: FileController())

    // 租户 / 租户套餐管理：JWT + 平台超管守卫（仅 tenantId=0 可操作，对齐 PlatformAdminGuard）
    let platformAdmin = protected.grouped(PlatformAdminGuard())
    try platformAdmin.register(collection: TenantController())
    try platformAdmin.register(collection: TenantPackageController())
}

struct HealthResponse: Content {
    var code: Int
    var msg: String
    var serverTime: String
}
