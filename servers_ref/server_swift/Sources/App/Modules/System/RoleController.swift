import Vapor

// 角色管理控制器（system/role）。端点路径/权限串逐字对齐 NestJS sys_role.controller.ts。
// 固定子路径(list/dataScope/changeStatus/authUser...)先于 :roleId 通配声明。
struct RoleController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "role")

        group.grouped(RequiresPermissions(["system:role:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["system:role:edit"]), RepeatSubmit()).put("dataScope", use: dataScope)
        group.grouped(RequiresPermissions(["system:role:edit"]), RepeatSubmit()).put("changeStatus", use: changeStatus)
        group.grouped(RequiresPermissions(["system:role:query"])).get("authUser", "allocatedList", use: allocatedList)
        group.grouped(RequiresPermissions(["system:role:query"])).get("authUser", "unallocatedList", use: unallocatedList)
        group.grouped(RequiresPermissions(["system:role:edit"]), RepeatSubmit()).put("authUser", "cancel", use: cancel)
        group.grouped(RequiresPermissions(["system:role:edit"]), RepeatSubmit()).put("authUser", "cancelAll", use: cancelAll)
        group.grouped(RequiresPermissions(["system:role:edit"]), RepeatSubmit()).put("authUser", "selectAll", use: selectAll)
        group.grouped(RequiresPermissions(["system:role:query"])).get(":roleId", use: one)
        group.grouped(RequiresPermissions(["system:role:add"]), RepeatSubmit()).post(use: add)
        group.grouped(RequiresPermissions(["system:role:edit"]), RepeatSubmit()).put(use: update)
        group.grouped(RequiresPermissions(["system:role:remove"])).delete(":roleIds", use: delete)
    }

    func list(_ req: Request) async throws -> PageResponse<SysRoleVO> {
        let dto = try req.query.decode(ReqSysRoleList.self)
        let (rows, total) = try await RoleService.list(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func one(_ req: Request) async throws -> OptionalDataResponse<SysRoleVO> {
        guard let roleId = req.parameters.get("roleId", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await RoleService.findById(req, roleId: roleId))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysRole.self)
        // roleKey 非空校验（对齐 @IsNotEmpty，空串→400，从入口挡掉唯一去重绕过）
        guard !dto.roleKey.isEmpty else { throw bizError("VALIDATION_FAILED", lang: req.requestLang) }
        try req.assertMaxLen(dto.roleName, 30)
        try await RoleService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysRole.self)
        // roleId>0 必填（对齐 @Min(1)，缺失/<=0→400，绝不掉进新增分支）
        guard let roleId = dto.roleId, roleId > 0 else { throw bizError("VALIDATION_FAILED", lang: req.requestLang) }
        // roleKey 非空校验（对齐 @IsNotEmpty，空串→400）
        guard !dto.roleKey.isEmpty else { throw bizError("VALIDATION_FAILED", lang: req.requestLang) }
        try req.assertMaxLen(dto.roleName, 30)
        try await RoleService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func dataScope(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqRoleDataScope.self)
        try await RoleService.updateDataScope(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func changeStatus(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqRoleChangeStatus.self)
        try await RoleService.changeStatus(req, roleId: dto.roleId, status: dto.status, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func delete(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("roleIds") else { throw apiError("参数错误") }
        let roleIds = raw.split(separator: ",").compactMap { Int($0) }
        try await RoleService.delete(req, roleIds: roleIds, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func allocatedList(_ req: Request) async throws -> PageResponse<SysUserVO> {
        let dto = try req.query.decode(ReqAllocatedList.self)
        let (rows, total) = try await RoleService.allocatedList(req, dto, reverse: false)
        return PageResponse(rows: rows, total: total)
    }

    func unallocatedList(_ req: Request) async throws -> PageResponse<SysUserVO> {
        let dto = try req.query.decode(ReqAllocatedList.self)
        let (rows, total) = try await RoleService.allocatedList(req, dto, reverse: true)
        return PageResponse(rows: rows, total: total)
    }

    // 单个取消（body）
    func cancel(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqRoleCancel.self)
        try await RoleService.cancel(req, roleId: dto.roleId, userIds: [dto.userId])
        return OkResponse()
    }

    // 批量取消（query，userIds csv）
    func cancelAll(_ req: Request) async throws -> OkResponse {
        let dto = try req.query.decode(ReqRoleCancelAll.self)
        let userIds = dto.userIds.split(separator: ",").compactMap { Int($0) }
        try await RoleService.cancel(req, roleId: dto.roleId, userIds: userIds)
        return OkResponse()
    }

    // 批量授权（query，userIds csv）
    func selectAll(_ req: Request) async throws -> OkResponse {
        let dto = try req.query.decode(ReqRoleCancelAll.self)
        let userIds = dto.userIds.split(separator: ",").compactMap { Int($0) }
        try await RoleService.selectAll(req, roleId: dto.roleId, userIds: userIds)
        return OkResponse()
    }
}
