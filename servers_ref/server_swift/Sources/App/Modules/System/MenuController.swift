import Vapor

// 菜单管理控制器（system/menu）。端点路径/权限串逐字对齐 NestJS sys_menu.controller.ts。
// treeselect/roleMenuTreeselect 多权限放行（被角色分配/租户套餐对话框调用）。
// 固定子路径(list/treeselect/list/exclude/...)先于 :menuId 通配。
struct MenuController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "menu")

        group.grouped(RequiresPermissions(["system:menu:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["system:menu:query", "system:role:query", "system:tenant:add", "system:tenant:edit"])).get("treeselect", use: treeselect)
        group.grouped(RequiresPermissions(["system:role:query", "system:menu:query"])).get("roleMenuTreeselect", ":roleId", use: roleMenuTreeselect)
        group.grouped(RequiresPermissions(["system:menu:query"])).get("list", "exclude", ":menuId", use: outList)
        group.grouped(RequiresPermissions(["system:menu:query"])).get(":menuId", use: one)
        group.grouped(RequiresPermissions(["system:menu:add"]), RepeatSubmit()).post(use: add)
        group.grouped(RequiresPermissions(["system:menu:edit"]), RepeatSubmit()).put(use: update)
        group.grouped(RequiresPermissions(["system:menu:remove"])).delete(":menuId", use: delete)
    }

    func list(_ req: Request) async throws -> DataResponse<[SysMenuVO]> {
        let dto = try req.query.decode(ReqSysMenuList.self)
        return DataResponse(try await MenuService.list(req, dto))
    }

    func treeselect(_ req: Request) async throws -> DataResponse<[TreeNode]> {
        DataResponse(try await MenuService.treeselect(req))
    }

    func roleMenuTreeselect(_ req: Request) async throws -> DataResponse<RoleMenuTreeVO> {
        guard let roleId = req.parameters.get("roleId", as: Int.self) else { throw apiError("参数错误") }
        let menus = try await MenuService.treeselect(req)
        let checkedKeys = try await MenuService.checkedKeys(req, roleId: roleId)
        return DataResponse(RoleMenuTreeVO(menus: menus, checkedKeys: checkedKeys))
    }

    func one(_ req: Request) async throws -> OptionalDataResponse<SysMenuVO> {
        guard let menuId = req.parameters.get("menuId", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await MenuService.findRawById(req, menuId: menuId))
    }

    func outList(_ req: Request) async throws -> DataResponse<[SysMenuVO]> {
        guard let menuId = req.parameters.get("menuId", as: Int.self) else { throw apiError("参数错误") }
        return DataResponse(try await MenuService.outList(req, menuId: menuId))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysMenu.self)
        try await MenuService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysMenu.self)
        guard dto.menuId != nil else { throw apiError("参数错误") }
        try await MenuService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func delete(_ req: Request) async throws -> OkResponse {
        guard let menuId = req.parameters.get("menuId", as: Int.self) else { throw apiError("参数错误") }
        try await MenuService.delete(req, menuId: menuId)
        return OkResponse()
    }
}

struct RoleMenuTreeVO: Content {
    var menus: [TreeNode]
    var checkedKeys: [Int]
}
