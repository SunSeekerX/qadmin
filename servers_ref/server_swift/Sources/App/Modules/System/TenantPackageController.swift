import Vapor

// 租户套餐控制器（system/tenant-package，受保护：JWT + PlatformAdminGuard）。
// 端点路径/权限串逐字对齐 NestJS sys_tenant_package.controller.ts。
// enabled-list 仅需平台超管（无细粒度权限串）；其余复用 system:tenant:* 权限串。
// 编辑/删除时通过回调级联到 TenantMgmtService（套餐菜单变更 / 在用校验）。
// 固定子路径(enabled-list/list)先于 :id 通配声明。
struct TenantPackageController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "tenant-package")

        group.get("enabled-list", use: enabledList)
        group.grouped(RequiresPermissions(["system:tenant:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["system:tenant:query"])).get(":id", use: one)
        group.grouped(RequiresPermissions(["system:tenant:add"])).post(use: add)
        group.grouped(RequiresPermissions(["system:tenant:edit"])).put(use: update)
        group.grouped(RequiresPermissions(["system:tenant:remove"])).delete(":ids", use: delete)
    }

    func enabledList(_ req: Request) async throws -> DataResponse<[SysPackageSimpleVO]> {
        DataResponse(try await TenantPackageService.listEnabled(req))
    }

    func list(_ req: Request) async throws -> PageResponse<SysPackageVO> {
        let dto = try req.query.decode(ReqSysPackageList.self)
        let (rows, total) = try await TenantPackageService.list(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func one(_ req: Request) async throws -> OptionalDataResponse<SysPackageVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await TenantPackageService.findById(req, packageId: id))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysPackage.self)
        try await TenantPackageService.addPackage(req, dto)
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysPackage.self)
        guard dto.packageId != nil else { throw apiError("参数错误") }
        try await TenantPackageService.updatePackage(req, dto) { packageId, menuIds in
            try await TenantMgmtService.onPackageMenuChange(req, packageId: packageId, menuIds: menuIds)
        }
        return OkResponse()
    }

    func delete(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("ids") else { throw apiError("参数错误") }
        let ids = raw.split(separator: ",").compactMap { Int($0) }
        try await TenantPackageService.delete(req, packageIds: ids, operatorName: try await req.operatorName()) { packageId in
            try await TenantMgmtService.countByPackageId(req, packageId: packageId)
        }
        return OkResponse()
    }
}
