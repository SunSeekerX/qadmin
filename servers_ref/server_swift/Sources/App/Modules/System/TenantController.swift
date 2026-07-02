import Vapor

// 租户管理控制器（system/tenant，受保护：JWT + PlatformAdminGuard）。
// 端点路径/权限串逐字对齐 NestJS sys_tenant.controller.ts（含 @Public 的端点见 TenantPublicController）。
// 固定子路径(list)先于 :id 通配声明。
struct TenantController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "tenant")

        group.grouped(RequiresPermissions(["system:tenant:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["system:tenant:query"])).get(":id", use: one)
        group.grouped(RequiresPermissions(["system:tenant:add"])).post(use: add)
        group.grouped(RequiresPermissions(["system:tenant:edit"])).put(use: update)
        group.grouped(RequiresPermissions(["system:tenant:remove"])).delete(":ids", use: delete)
    }

    func list(_ req: Request) async throws -> PageResponse<SysTenantVO> {
        let dto = try req.query.decode(ReqSysTenantList.self)
        let (rows, total) = try await TenantMgmtService.list(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func one(_ req: Request) async throws -> OptionalDataResponse<SysTenantVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await TenantMgmtService.findById(req, tenantId: id))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysTenant.self)
        try await TenantMgmtService.createTenant(req, dto, createBy: try await req.operatorName())
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqUpdateSysTenant.self)
        try await TenantMgmtService.updateTenant(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func delete(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("ids") else { throw apiError("参数错误") }
        let ids = raw.split(separator: ",").compactMap { Int($0) }
        try await TenantMgmtService.deleteTenant(req, tenantIds: ids, operatorName: try await req.operatorName())
        return OkResponse()
    }
}
