import Vapor

// 在线用户控制器（monitor/online）。端点路径/权限串逐字对齐 NestJS mon_online.controller.ts。
// 强退用 :tokenKey（online key 字符串，前端传完整 key）。
struct OnlineController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("monitor", "online")
        group.grouped(RequiresPermissions(["monitor:online:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["monitor:online:forceLogout"])).delete(":tokenKey", use: forceLogout)
    }

    func list(_ req: Request) async throws -> PageResponse<MonOnlineVO> {
        let dto = try req.query.decode(ReqMonOnline.self)
        let rows = try await OnlineService.list(req.application.redis, dto)
        return PageResponse(rows: rows, total: rows.count)
    }

    func forceLogout(_ req: Request) async throws -> OkResponse {
        guard let tokenKey = req.parameters.get("tokenKey") else { throw apiError("参数错误") }
        try await OnlineService.forceLogout(req.application.redis, tokenKey: tokenKey)
        return OkResponse()
    }
}
