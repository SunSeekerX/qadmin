import Vapor

// 邮件控制器（system/mail）。端点路径/权限串逐字对齐 NestJS sys_mail.controller.ts。
// 固定子路径(account/list、account/enabled-list)先于 account/:id 通配声明。
struct MailController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "mail")

        // ===== 账号 =====
        group.grouped(RequiresPermissions(["system:mail-account:query"])).get("account", "list", use: accountList)
        group.get("account", "enabled-list", use: accountEnabledList)
        group.grouped(RequiresPermissions(["system:mail-account:query"])).get("account", ":id", use: accountDetail)
        group.grouped(RequiresPermissions(["system:mail-account:add"])).post("account", use: addAccount)
        group.grouped(RequiresPermissions(["system:mail-account:edit"])).put("account", use: updateAccount)
        group.grouped(RequiresPermissions(["system:mail-account:remove"])).delete("account", ":ids", use: deleteAccount)

        // ===== 模板 =====
        group.grouped(RequiresPermissions(["system:mail-template:query"])).get("template", "list", use: templateList)
        group.grouped(RequiresPermissions(["system:mail-template:query"])).get("template", ":id", use: templateDetail)
        group.grouped(RequiresPermissions(["system:mail-template:add"])).post("template", use: addTemplate)
        group.grouped(RequiresPermissions(["system:mail-template:edit"])).put("template", use: updateTemplate)
        group.grouped(RequiresPermissions(["system:mail-template:remove"])).delete("template", ":ids", use: deleteTemplate)

        // ===== 日志 / 发送 =====
        group.grouped(RequiresPermissions(["system:mail-log:query"])).get("log", "list", use: logList)
        group.grouped(RequiresPermissions(["system:mail-template:edit"])).post("send-test", use: sendTest)
    }

    // ===== 账号 =====

    func accountList(_ req: Request) async throws -> PageResponse<SysMailAccountVO> {
        let dto = try req.query.decode(ReqSysMailAccountList.self)
        let (rows, total) = try await MailMgmtService.accountList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func accountEnabledList(_ req: Request) async throws -> DataResponse<[SysMailAccountSimpleVO]> {
        DataResponse(try await MailMgmtService.accountEnabledList(req))
    }

    func accountDetail(_ req: Request) async throws -> OptionalDataResponse<SysMailAccountVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await MailMgmtService.findAccountById(req, id: id))
    }

    func addAccount(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysMailAccount.self)
        try await MailMgmtService.addAccount(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func updateAccount(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysMailAccount.self)
        try await MailMgmtService.updateAccount(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func deleteAccount(_ req: Request) async throws -> OkResponse {
        try await MailMgmtService.deleteAccount(req, ids: parseIds(req, "ids"))
        return OkResponse()
    }

    // ===== 模板 =====

    func templateList(_ req: Request) async throws -> PageResponse<SysMailTemplateVO> {
        let dto = try req.query.decode(ReqSysMailTemplateList.self)
        let (rows, total) = try await MailMgmtService.templateList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func templateDetail(_ req: Request) async throws -> OptionalDataResponse<SysMailTemplateVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await MailMgmtService.findTemplateById(req, id: id))
    }

    func addTemplate(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysMailTemplate.self)
        try await MailMgmtService.addTemplate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func updateTemplate(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysMailTemplate.self)
        try await MailMgmtService.updateTemplate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func deleteTemplate(_ req: Request) async throws -> OkResponse {
        try await MailMgmtService.deleteTemplate(req, ids: parseIds(req, "ids"))
        return OkResponse()
    }

    // ===== 日志 / 发送 =====

    func logList(_ req: Request) async throws -> PageResponse<SysMailLogVO> {
        let dto = try req.query.decode(ReqSysMailLogList.self)
        let (rows, total) = try await MailMgmtService.logList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func sendTest(_ req: Request) async throws -> DataResponse<SendResult> {
        let dto = try req.content.decode(ReqSendSysMail.self)
        let result = try await MailMgmtService.send(req, to: dto.to, templateCode: dto.templateCode, params: dto.params)
        return DataResponse(result)
    }
}

// ids 路径参数解析（逗号分隔 → [Int]）
func parseIds(_ req: Request, _ name: String) -> [Int] {
    guard let raw = req.parameters.get(name) else { return [] }
    return raw.split(separator: ",").compactMap { Int($0) }
}
