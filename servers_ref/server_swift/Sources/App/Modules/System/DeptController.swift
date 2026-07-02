import Vapor

// 部门管理控制器（system/dept）。端点路径/权限串逐字对齐 NestJS sys_dept.controller.ts。
// treeselect 接 dataScope（按数据权限过滤可见部门）；roleDeptTreeselect 多权限放行。
// 固定子路径先于 :deptId 通配。
struct DeptController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "dept")

        group.grouped(RequiresPermissions(["system:dept:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["system:dept:query", "system:user:add", "system:user:edit"])).get("treeselect", use: treeselect)
        group.grouped(RequiresPermissions(["system:role:query", "system:dept:query"])).get("roleDeptTreeselect", ":roleId", use: roleDeptTreeselect)
        group.grouped(RequiresPermissions(["system:dept:query"])).get("list", "exclude", ":deptId", use: outList)
        group.grouped(RequiresPermissions(["system:dept:query"])).get(":deptId", use: one)
        group.grouped(RequiresPermissions(["system:dept:add"]), RepeatSubmit()).post(use: add)
        group.grouped(RequiresPermissions(["system:dept:edit"]), RepeatSubmit()).put(use: update)
        group.grouped(RequiresPermissions(["system:dept:remove"])).delete(":deptId", use: delete)
    }

    func list(_ req: Request) async throws -> DataResponse<[SysDeptVO]> {
        let dto = try req.query.decode(ReqSysDeptList.self)
        return DataResponse(try await DeptService.list(req, dto))
    }

    // 部门树（按数据权限：dataScope 别名 dept/user）
    func treeselect(_ req: Request) async throws -> DataResponse<[TreeNode]> {
        let dataScopeSql = try await AuthzService.buildDataScope(req, deptAlias: "dept", userAlias: "user")
        return DataResponse(try await DeptService.treeselectByOrg(req, dataScopeSql: dataScopeSql))
    }

    func roleDeptTreeselect(_ req: Request) async throws -> DataResponse<RoleDeptTreeVO> {
        guard let roleId = req.parameters.get("roleId", as: Int.self) else { throw apiError("参数错误") }
        let depts = try await DeptService.treeselect(req)
        let checkedKeys = try await DeptService.checkedKeys(req, roleId: roleId)
        return DataResponse(RoleDeptTreeVO(depts: depts, checkedKeys: checkedKeys))
    }

    func one(_ req: Request) async throws -> OptionalDataResponse<SysDeptVO> {
        guard let deptId = req.parameters.get("deptId", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await DeptService.findRawById(req, deptId: deptId))
    }

    func outList(_ req: Request) async throws -> DataResponse<[SysDeptVO]> {
        guard let deptId = req.parameters.get("deptId", as: Int.self) else { throw apiError("参数错误") }
        return DataResponse(try await DeptService.outList(req, deptId: deptId))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysDept.self)
        try await DeptService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysDept.self)
        guard dto.deptId != nil else { throw apiError("参数错误") }
        try await DeptService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func delete(_ req: Request) async throws -> OkResponse {
        guard let deptId = req.parameters.get("deptId", as: Int.self) else { throw apiError("参数错误") }
        try await DeptService.delete(req, deptId: deptId, operatorName: try await req.operatorName())
        return OkResponse()
    }
}

struct RoleDeptTreeVO: Content {
    var depts: [TreeNode]
    var checkedKeys: [Int]
}
