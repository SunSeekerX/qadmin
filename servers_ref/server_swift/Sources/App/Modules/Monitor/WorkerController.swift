import Vapor

// Worker 监控控制器（monitor/worker）。端点路径/权限串逐字对齐 NestJS mon_worker.controller.ts。
// 本端聚合 qadmin:workers 跨语言在线 worker；trends（历史采样）本端未采集，见 openDecisions。
struct WorkerController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("monitor", "worker")
        group.grouped(RequiresPermissions(["monitor:resource:list"])).get("list", use: list)
        group.grouped(RequiresPermissions(["monitor:resource:list"])).get("metrics", use: metrics)
    }

    func list(_ req: Request) async throws -> DataResponse<[WorkerInfoVO]> {
        let workers = try await WorkerQueryService.workerList(req.application.redis)
        return DataResponse(workers)
    }

    func metrics(_ req: Request) async throws -> DataResponse<WorkerMetricsResult> {
        let result = try await WorkerQueryService.allWorkerMetrics(req.application.redis)
        return DataResponse(result)
    }
}
