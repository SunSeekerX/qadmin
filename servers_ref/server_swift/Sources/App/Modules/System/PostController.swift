import Vapor

// 岗位控制器（system/post）。端点路径/权限串逐字对齐 NestJS sys_post.controller.ts。
// 固定子路径(list)先于 :postId 通配声明。
struct PostController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "post")

        group.grouped(RequiresPermissions(["system:post:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["system:post:query"])).get(":postId", use: one)
        group.grouped(RequiresPermissions(["system:post:add"]), RepeatSubmit()).post(use: add)
        group.grouped(RequiresPermissions(["system:post:edit"]), RepeatSubmit()).put(use: update)
        group.grouped(RequiresPermissions(["system:post:remove"])).delete(":postIds", use: delete)
    }

    func list(_ req: Request) async throws -> PageResponse<SysPostFullVO> {
        let dto = try req.query.decode(ReqSysPostList.self)
        let (rows, total) = try await PostMgmtService.list(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func one(_ req: Request) async throws -> OptionalDataResponse<SysPostFullVO> {
        guard let postId = req.parameters.get("postId", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await PostMgmtService.findById(req, postId: postId))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysPost.self)
        try validate(req, dto)
        try await PostMgmtService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysPost.self)
        guard dto.postId != nil else { throw apiError("参数错误") }
        try validate(req, dto)
        try await PostMgmtService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    // 输入校验：postCode≤64 / postName≤50（对齐 NestJS SysPost 实体装饰器）
    private func validate(_ req: Request, _ dto: ReqAddSysPost) throws {
        try req.assertMaxLen(dto.postCode, 64)
        try req.assertMaxLen(dto.postName, 50)
    }

    func delete(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("postIds") else { throw apiError("参数错误") }
        let postIds = raw.split(separator: ",").compactMap { Int($0) }
        try await PostMgmtService.delete(req, postIds: postIds)
        return OkResponse()
    }
}
