import Vapor

// 参数配置控制器（system/config）。端点路径/权限串逐字对齐 NestJS sys_config.controller.ts。
// 固定子路径(list/refreshCache/configKey)先于 :configId 通配声明。
struct ConfigController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "config")

        group.grouped(RequiresPermissions(["system:config:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["system:config:remove"])).delete("refreshCache", use: refreshCache)
        group.grouped(RequiresPermissions(["system:config:query"])).get("configKey", ":configKey", use: oneByConfigKey)
        group.grouped(RequiresPermissions(["system:config:query"])).get(":configId", use: one)
        group.grouped(RequiresPermissions(["system:config:add"]), RepeatSubmit()).post(use: add)
        group.grouped(RequiresPermissions(["system:config:edit"]), RepeatSubmit()).put(use: update)
        group.grouped(RequiresPermissions(["system:config:remove"])).delete(":configIds", use: delete)
    }

    func list(_ req: Request) async throws -> PageResponse<SysConfigVO> {
        let dto = try req.query.decode(ReqSysConfigList.self)
        let (rows, total) = try await ConfigMgmtService.list(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func one(_ req: Request) async throws -> OptionalDataResponse<SysConfigVO> {
        guard let configId = req.parameters.get("configId", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await ConfigMgmtService.findById(req, configId: configId))
    }

    func oneByConfigKey(_ req: Request) async throws -> ScalarStringResponse {
        guard let configKey = req.parameters.get("configKey") else { throw apiError("参数错误") }
        return ScalarStringResponse(try await ConfigMgmtService.lazyFindByConfigKey(req, configKey: configKey))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysConfig.self)
        try validate(req, dto)
        try await ConfigMgmtService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysConfig.self)
        guard dto.configId != nil else { throw apiError("参数错误") }
        try validate(req, dto)
        try await ConfigMgmtService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    // 输入校验：configKey≤100 / configValue≤500 / configType ∈ {Y,N}（对齐 NestJS SysConfig 实体装饰器）
    private func validate(_ req: Request, _ dto: ReqAddSysConfig) throws {
        try req.assertMaxLen(dto.configKey, 100)
        try req.assertMaxLen(dto.configValue, 500)
        try req.assertEnum(dto.configType, ["Y", "N"])
    }

    func delete(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("configIds") else { throw apiError("参数错误") }
        let configIds = raw.split(separator: ",").compactMap { Int($0) }
        try await ConfigMgmtService.delete(req, configIds: configIds)
        return OkResponse()
    }

    func refreshCache(_ req: Request) async throws -> OkResponse {
        try await ConfigMgmtService.refreshCache(req)
        return OkResponse()
    }
}
