import Vapor

// 通知公告控制器（system/notice）。端点路径/权限串逐字对齐 NestJS sys_notice.controller.ts。
// 固定子路径(list)先于 :noticeId 通配声明。
struct NoticeController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "notice")

        group.grouped(RequiresPermissions(["system:notice:query"])).get("list", use: list)
        group.grouped(RequiresPermissions(["system:notice:query"])).get(":noticeId", use: one)
        group.grouped(RequiresPermissions(["system:notice:add"]), RepeatSubmit()).post(use: add)
        group.grouped(RequiresPermissions(["system:notice:edit"]), RepeatSubmit()).put(use: update)
        group.grouped(RequiresPermissions(["system:notice:remove"])).delete(":noticeIds", use: delete)
    }

    func list(_ req: Request) async throws -> PageResponse<SysNoticeVO> {
        let dto = try req.query.decode(ReqSysNoticeList.self)
        let (rows, total) = try await NoticeMgmtService.list(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func one(_ req: Request) async throws -> OptionalDataResponse<SysNoticeVO> {
        guard let noticeId = req.parameters.get("noticeId", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await NoticeMgmtService.findById(req, noticeId: noticeId))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysNotice.self)
        try req.assertMaxLen(dto.noticeTitle, 50)
        try await NoticeMgmtService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysNotice.self)
        guard dto.noticeId != nil else { throw apiError("参数错误") }
        try req.assertMaxLen(dto.noticeTitle, 50)
        try await NoticeMgmtService.addOrUpdate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func delete(_ req: Request) async throws -> OkResponse {
        guard let raw = req.parameters.get("noticeIds") else { throw apiError("参数错误") }
        let noticeIds = raw.split(separator: ",").compactMap { Int($0) }
        try await NoticeMgmtService.delete(req, noticeIds: noticeIds)
        return OkResponse()
    }
}
