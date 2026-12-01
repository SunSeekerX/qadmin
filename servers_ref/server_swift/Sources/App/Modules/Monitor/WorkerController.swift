import Vapor

// Worker 监控控制器（monitor/worker）。端点路径/权限串逐字对齐 NestJS mon_worker.controller.ts。
// 本端聚合 qadmin:workers 跨语言在线 worker；trends（历史采样）本端未采集，见 openDecisions。
struct WorkerController: RouteCollection {
    let streamFeed: WorkerStreamFeed

    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("monitor", "worker")
        group.grouped(RequiresPermissions(["monitor:resource:list"])).get("list", use: list)
        group.grouped(RequiresPermissions(["monitor:resource:list"])).get("metrics", use: metrics)
        routes.grouped("monitor", "dashboard")
            .grouped(RequiresPermissions(["monitor:resource:list"]))
            .get("worker-stream", use: stream)
    }

    func list(_ req: Request) async throws -> DataResponse<[WorkerInfoVO]> {
        let workers = try await WorkerQueryService.workerList(req.application.redis)
        return DataResponse(workers)
    }

    func metrics(_ req: Request) async throws -> DataResponse<WorkerMetricsResult> {
        let result = try await WorkerQueryService.allWorkerMetrics(req.application.redis)
        return DataResponse(result)
    }

    func stream(_ req: Request) async throws -> Response {
        let jwtGuard = JWTGuard(jwt: JWTHelper())
        let permissionGuard = RequiresPermissions(["monitor:resource:list"])
        return try await Self.response(feed: streamFeed, logger: req.logger, authorize: {
            try await jwtGuard.authorize(req)
            try await permissionGuard.authorize(req)
            try await TenantService.validTenant(req.sql, tenantId: req.requireUser().tenantId, lang: req.requestLang)
        })
    }

    static func response(feed: WorkerStreamFeed, logger: Logger, writeTimeoutNanoseconds: UInt64 = 30_000_000_000, authorize: @escaping @Sendable () async throws -> Void) async throws -> Response {
        try await authorize()
        let response = Response(status: .ok)
        response.headers.replaceOrAdd(name: .contentType, value: "text/event-stream")
        response.headers.replaceOrAdd(name: .cacheControl, value: "no-cache, no-transform")
        response.headers.replaceOrAdd(name: "X-Accel-Buffering", value: "no")
        let connection = WorkerStreamTask()
        response.body = .init(stream: { writer in
          connection.start {
            do {
                try await WorkerStreamSession.run(feed: feed, authorize: authorize, write: { frame in
                    try await writer.write(.buffer(ByteBuffer(string: frame))).get()
                }, abort: { error in
                    writer.eventLoop.execute { writer.write(.error(error), promise: nil) }
                }, writeTimeoutNanoseconds: writeTimeoutNanoseconds)
                try await writer.write(.end).get()
            } catch {
                if !(error is CancellationError) { logger.debug("Worker stream closed: \(String(describing: error))") }
                writer.eventLoop.execute { writer.write(.error(error), promise: nil) }
            }
          }
        })
        return response
    }
}

private final class WorkerStreamTask: @unchecked Sendable {
    private let lock = NSLock()
    private var task: Task<Void, Never>?

    func start(_ operation: @escaping @Sendable () async -> Void) {
        lock.lock()
        if let task {
            lock.unlock()
            task.cancel()
            return
        }
        task = Task { await operation() }
        lock.unlock()
    }
}
