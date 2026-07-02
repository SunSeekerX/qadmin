import Vapor

// 日志管理控制器（monitor/operlog + monitor/logininfor）。端点路径/权限串逐字对齐 NestJS mon_log.controller.ts。
// 固定子路径（list/clean）先于 :ids 通配声明。导出端点本端暂以 list 返回（无 Excel 依赖，见 openDecisions）。
struct LogController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let operlog = routes.grouped("monitor", "operlog")
        operlog.grouped(RequiresPermissions(["monitor:operlog:query"])).get("list", use: operLogList)
        operlog.grouped(RequiresPermissions(["monitor:operlog:remove"])).delete("clean", use: cleanOperLog)
        operlog.grouped(RequiresPermissions(["monitor:operlog:remove"])).delete(":operLogIds", use: deleteOperLog)

        let logininfor = routes.grouped("monitor", "logininfor")
        logininfor.grouped(RequiresPermissions(["monitor:logininfor:query"])).get("list", use: logininforList)
        logininfor.grouped(RequiresPermissions(["monitor:logininfor:remove"])).delete("clean", use: cleanLogininfor)
        logininfor.grouped(RequiresPermissions(["monitor:logininfor:remove"])).delete(":logininforIds", use: deleteLogininfor)
    }

    // ========== 操作日志 ==========

    func operLogList(_ req: Request) async throws -> PageResponse<MonOperLogVO> {
        let dto = try req.query.decode(ReqMonOperLogList.self)
        let (rows, total) = try await LogService.operLogList(req.sql, dto)
        return PageResponse(rows: rows, total: total)
    }

    func cleanOperLog(_ req: Request) async throws -> OkResponse {
        try await LogService.cleanOperLog(req.sql)
        return OkResponse()
    }

    func deleteOperLog(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("operLogIds") else { throw apiError("参数错误") }
        let ids = raw.split(separator: ",").compactMap { Int($0) }
        try await LogService.deleteOperLog(req.sql, operIds: ids)
        return OkResponse()
    }

    // ========== 登录日志 ==========

    func logininforList(_ req: Request) async throws -> PageResponse<MonLogininforVO> {
        let dto = try req.query.decode(ReqMonLogininforList.self)
        let (rows, total) = try await LogService.logininforList(req.sql, dto)
        return PageResponse(rows: rows, total: total)
    }

    func cleanLogininfor(_ req: Request) async throws -> OkResponse {
        try await LogService.cleanLogininfor(req.sql)
        return OkResponse()
    }

    func deleteLogininfor(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("logininforIds") else { throw apiError("参数错误") }
        let ids = raw.split(separator: ",").compactMap { Int($0) }
        try await LogService.deleteLogininfor(req.sql, infoIds: ids)
        return OkResponse()
    }
}
