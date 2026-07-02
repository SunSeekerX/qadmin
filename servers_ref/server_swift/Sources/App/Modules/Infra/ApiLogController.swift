import Vapor

// API 日志控制器（薄壳）。控制器基址 infra/api-log，端点/权限串逐字对齐 NestJS api_log.controller.ts / PHP routes.php。
struct ApiLogController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("infra", "api-log")
        group.grouped(RequiresPermissions(["infra:api-access-log:query"])).get("access", "list", use: accessList)
        group.grouped(RequiresPermissions(["infra:api-error-log:query"])).get("error", "list", use: errorList)
        group.grouped(RequiresPermissions(["infra:api-access-log:remove"])).delete("access", "clean", use: clean)
        group.grouped(RequiresPermissions(["infra:api-error-log:edit"])).put("error", ":id", "process", use: process)
    }

    func accessList(_ req: Request) async throws -> PageResponse<ApiAccessLogVO> {
        let dto = try req.query.decode(ReqApiAccessLogList.self)
        let (rows, total) = try await ApiLogService.accessList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func errorList(_ req: Request) async throws -> PageResponse<ApiErrorLogVO> {
        let dto = try req.query.decode(ReqApiErrorLogList.self)
        let (rows, total) = try await ApiLogService.errorList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    // 更新错误日志处理状态：id 路径参数，status 走 query（前端 params:{status}）
    func process(_ req: Request) async throws -> OkResponse {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let status = req.query[String.self, at: "status"] ?? ""
        try await ApiLogService.updateErrorProcess(req, id: id, processStatus: status)
        return OkResponse()
    }

    func clean(_ req: Request) async throws -> OkResponse {
        try await ApiLogService.cleanAccess(req)
        return OkResponse()
    }
}
