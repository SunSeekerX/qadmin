import Vapor

// 个人 UI 偏好端点（system/user/pref/*，仅登录可访问，无细粒度权限串）。
// 逐字对齐 NestJS sys_user.controller.ts 的 pref/pagination GET/PUT。
// 注册在 JWTGuard 之后；两段路径 pref/pagination 与 UserController 的 :userId 不冲突（段数不同）。
struct UserPrefController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "user", "pref")

        group.get("pagination", use: paginationPref)
        group.put("pagination", use: updatePaginationPref)
    }

    // 个人分页偏好（挡位配置 + 各位置选择的 pageSize）
    func paginationPref(_ req: Request) async throws -> DataResponse<PaginationPrefVO> {
        let userId = try req.requireUser().userId
        let configValue = try await ConfigMgmtService.lazyFindByConfigKey(req, configKey: "pagination_page_sizes_admin")
        let pagination = try await UiPrefService.getPagination(req, userId: userId)
        return DataResponse(PaginationPrefVO(pageSizes: UiPrefService.parsePageSizes(configValue), pagination: pagination))
    }

    // 保存个人某位置选择的 pageSize
    func updatePaginationPref(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqUpdatePaginationPref.self)
        let userId = try req.requireUser().userId
        try await UiPrefService.setPagination(req, userId: userId, key: dto.key, size: dto.size)
        return OkResponse()
    }
}

// 分页偏好响应（pageSizes 可为 null → 前端默认挡位兜底）
struct PaginationPrefVO: Content {
    var pageSizes: [Int]?
    var pagination: [String: Int]
}
