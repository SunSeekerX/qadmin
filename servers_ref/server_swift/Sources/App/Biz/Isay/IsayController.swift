import Vapor

// 随言控制器（isay）。端点路径/权限串逐字对齐 NestJS modules_biz/isay/isay.controller.ts。
// public 列表公开（@Public，强制 status='0'）；其余按 biz:isay:add/query/edit/remove 权限串。
// 仿 SocialController：注册在未鉴权组，受保护子路由套 JWTGuard。固定子路径(public/list)先于 :id 通配。
struct IsayController: RouteCollection {
    let jwt: JWTHelper

    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("isay")

        // ===== 公开端点（@Public）：发布态语录列表 =====
        group.get("public", use: publicList)

        // ===== 受保护端点 =====
        let p = group.grouped(JWTGuard(jwt: jwt))
        p.grouped(RequiresPermissions(["biz:isay:add"])).post(use: add)
        p.grouped(RequiresPermissions(["biz:isay:query"])).get("list", use: list)
        p.grouped(RequiresPermissions(["biz:isay:query"])).get(":id", use: one)
        p.grouped(RequiresPermissions(["biz:isay:edit"])).put(use: update)
        p.grouped(RequiresPermissions(["biz:isay:remove"])).delete(":ids", use: delete)
    }

    func publicList(_ req: Request) async throws -> PageResponse<IsayPublicVO> {
        let dto = try req.query.decode(ReqIsayList.self)
        let (rows, total) = try await IsayService.publicList(req.sql, dto)
        return PageResponse(rows: rows, total: total)
    }

    func list(_ req: Request) async throws -> PageResponse<IsayVO> {
        let dto = try req.query.decode(ReqIsayList.self)
        let (rows, total) = try await IsayService.list(req.sql, dto)
        return PageResponse(rows: rows, total: total)
    }

    func one(_ req: Request) async throws -> OptionalDataResponse<IsayVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await IsayService.findById(req.sql, id: id))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddIsay.self)
        try await IsayService.add(req.sql, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqUpdateIsay.self)
        try await IsayService.update(req.sql, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func delete(_ req: Request) async throws -> OkResponse {
        try await IsayService.delete(req.sql, ids: parseIds(req, "ids"))
        return OkResponse()
    }
}
