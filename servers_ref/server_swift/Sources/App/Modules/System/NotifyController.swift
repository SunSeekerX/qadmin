import Vapor

// 站内信控制器（system/notify）。端点路径/权限串逐字对齐 NestJS sys_notify.controller.ts。
// 模板管理需权限串；我的消息端点仅需登录（无权限串，对齐 NestJS）。
struct NotifyController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "notify")

        // ===== 模板管理 =====
        group.grouped(RequiresPermissions(["system:notify-template:query"])).get("template", "list", use: templateList)
        group.grouped(RequiresPermissions(["system:notify-template:query"])).get("template", ":id", use: templateDetail)
        group.grouped(RequiresPermissions(["system:notify-template:add"])).post("template", use: addTemplate)
        group.grouped(RequiresPermissions(["system:notify-template:edit"])).put("template", use: updateTemplate)
        group.grouped(RequiresPermissions(["system:notify-template:remove"])).delete("template", ":ids", use: deleteTemplate)
        group.grouped(RequiresPermissions(["system:notify-template:edit"])).post("send-test", use: sendTest)

        // ===== 我的消息（仅登录） =====
        group.get("message", "my-list", use: myList)
        group.get("message", "unread-count", use: unreadCount)
        group.put("message", "read", use: read)
        group.put("message", "read-all", use: readAll)
        group.delete("message", ":ids", use: deleteMessage)
    }

    // ===== 模板管理 =====

    func templateList(_ req: Request) async throws -> PageResponse<SysNotifyTemplateVO> {
        let dto = try req.query.decode(ReqSysNotifyTemplateList.self)
        let (rows, total) = try await NotifyMgmtService.templateList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func templateDetail(_ req: Request) async throws -> OptionalDataResponse<SysNotifyTemplateVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await NotifyMgmtService.findTemplateById(req, id: id))
    }

    func addTemplate(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysNotifyTemplate.self)
        try await NotifyMgmtService.addTemplate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func updateTemplate(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysNotifyTemplate.self)
        try await NotifyMgmtService.updateTemplate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func deleteTemplate(_ req: Request) async throws -> OkResponse {
        try await NotifyMgmtService.deleteTemplate(req, ids: parseIds(req, "ids"))
        return OkResponse()
    }

    func sendTest(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqSendSysNotify.self)
        try await NotifyMgmtService.send(req, code: dto.templateCode, userId: dto.userId, params: dto.params)
        return OkResponse()
    }

    // ===== 我的消息 =====

    func myList(_ req: Request) async throws -> PageResponse<SysNotifyMessageVO> {
        let dto = try req.query.decode(ReqSysMyMessageList.self)
        let userId = try req.requireUser().userId
        let (rows, total) = try await NotifyMgmtService.myList(req, userId: userId, dto)
        return PageResponse(rows: rows, total: total)
    }

    func unreadCount(_ req: Request) async throws -> ScalarIntResponse {
        let userId = try req.requireUser().userId
        return ScalarIntResponse(try await NotifyMgmtService.unreadCount(req, userId: userId))
    }

    func read(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqSysRead.self)
        let userId = try req.requireUser().userId
        try await NotifyMgmtService.markRead(req, userId: userId, ids: dto.ids)
        return OkResponse()
    }

    func readAll(_ req: Request) async throws -> OkResponse {
        let userId = try req.requireUser().userId
        try await NotifyMgmtService.markAllRead(req, userId: userId)
        return OkResponse()
    }

    func deleteMessage(_ req: Request) async throws -> OkResponse {
        let userId = try req.requireUser().userId
        try await NotifyMgmtService.deleteMessage(req, userId: userId, ids: parseIds(req, "ids"))
        return OkResponse()
    }
}
