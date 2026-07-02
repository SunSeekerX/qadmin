import Vapor

// 资源监控控制器（monitor/resource）。端点路径/权限串逐字对齐 NestJS mon_resource.controller.ts。
struct MonResourceController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let res = routes.grouped("monitor", "resource").grouped(RequiresPermissions(["monitor:resource:list"]))
        res.get("table-sizes", use: getTableSizes)
        res.get("table-sizes", "trend", use: getTableSizeTrend)
        res.get("redis-memory", use: getRedisMemory)
        res.get("redis-memory", "history", use: getRedisMemoryHistory)
    }

    func getTableSizes(_ req: Request) async throws -> DataResponse<[TableSizeRow]> {
        DataResponse(try await MonResourceMonitorService.getLatestTableSizes(req.sql))
    }

    func getTableSizeTrend(_ req: Request) async throws -> DataResponse<[TableSizeRow]> {
        let dto = try req.query.decode(ReqTableSizeTrend.self)
        return DataResponse(try await MonResourceMonitorService.getTableSizeTrend(req.sql, tableName: dto.tableName, days: dto.days ?? 7))
    }

    func getRedisMemory(_ req: Request) async throws -> OptionalDataResponse<AnyCodable> {
        OptionalDataResponse(try await MonResourceMonitorService.getLatestRedisMemory(req.application.redis))
    }

    func getRedisMemoryHistory(_ req: Request) async throws -> DataResponse<[AnyCodable]> {
        let dto = try req.query.decode(ReqRedisMemoryHistory.self)
        return DataResponse(try await MonResourceMonitorService.getRedisMemoryHistory(req.application.redis, limit: dto.limit ?? 24))
    }
}
