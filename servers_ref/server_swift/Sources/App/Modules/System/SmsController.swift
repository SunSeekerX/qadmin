import Vapor

// 短信控制器（system/sms）。端点路径/权限串逐字对齐 NestJS sys_sms.controller.ts。
// 固定子路径(channel/list、channel/enabled-list)先于 channel/:id 通配声明。
struct SmsController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "sms")

        // ===== 渠道 =====
        group.grouped(RequiresPermissions(["system:sms-channel:query"])).get("channel", "list", use: channelList)
        group.get("channel", "enabled-list", use: channelEnabledList)
        group.grouped(RequiresPermissions(["system:sms-channel:query"])).get("channel", ":id", use: channelDetail)
        group.grouped(RequiresPermissions(["system:sms-channel:add"])).post("channel", use: addChannel)
        group.grouped(RequiresPermissions(["system:sms-channel:edit"])).put("channel", use: updateChannel)
        group.grouped(RequiresPermissions(["system:sms-channel:remove"])).delete("channel", ":ids", use: deleteChannel)

        // ===== 模板 =====
        group.grouped(RequiresPermissions(["system:sms-template:query"])).get("template", "list", use: templateList)
        group.grouped(RequiresPermissions(["system:sms-template:query"])).get("template", ":id", use: templateDetail)
        group.grouped(RequiresPermissions(["system:sms-template:add"])).post("template", use: addTemplate)
        group.grouped(RequiresPermissions(["system:sms-template:edit"])).put("template", use: updateTemplate)
        group.grouped(RequiresPermissions(["system:sms-template:remove"])).delete("template", ":ids", use: deleteTemplate)

        // ===== 日志 / 发送 =====
        group.grouped(RequiresPermissions(["system:sms-log:query"])).get("log", "list", use: logList)
        group.grouped(RequiresPermissions(["system:sms-template:edit"])).post("send-test", use: sendTest)
    }

    // ===== 渠道 =====

    func channelList(_ req: Request) async throws -> PageResponse<SysSmsChannelVO> {
        let dto = try req.query.decode(ReqSysSmsChannelList.self)
        let (rows, total) = try await SmsMgmtService.channelList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func channelEnabledList(_ req: Request) async throws -> DataResponse<[SysSmsChannelSimpleVO]> {
        DataResponse(try await SmsMgmtService.channelEnabledList(req))
    }

    func channelDetail(_ req: Request) async throws -> OptionalDataResponse<SysSmsChannelVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await SmsMgmtService.findChannelById(req, id: id))
    }

    func addChannel(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysSmsChannel.self)
        try await SmsMgmtService.addChannel(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func updateChannel(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysSmsChannel.self)
        try await SmsMgmtService.updateChannel(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func deleteChannel(_ req: Request) async throws -> OkResponse {
        try await SmsMgmtService.deleteChannel(req, ids: parseIds(req, "ids"))
        return OkResponse()
    }

    // ===== 模板 =====

    func templateList(_ req: Request) async throws -> PageResponse<SysSmsTemplateVO> {
        let dto = try req.query.decode(ReqSysSmsTemplateList.self)
        let (rows, total) = try await SmsMgmtService.templateList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func templateDetail(_ req: Request) async throws -> OptionalDataResponse<SysSmsTemplateVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await SmsMgmtService.findTemplateById(req, id: id))
    }

    func addTemplate(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysSmsTemplate.self)
        try await SmsMgmtService.addTemplate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func updateTemplate(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysSmsTemplate.self)
        try await SmsMgmtService.updateTemplate(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func deleteTemplate(_ req: Request) async throws -> OkResponse {
        try await SmsMgmtService.deleteTemplate(req, ids: parseIds(req, "ids"))
        return OkResponse()
    }

    // ===== 日志 / 发送 =====

    func logList(_ req: Request) async throws -> PageResponse<SysSmsLogVO> {
        let dto = try req.query.decode(ReqSysSmsLogList.self)
        let (rows, total) = try await SmsMgmtService.logList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func sendTest(_ req: Request) async throws -> DataResponse<SendResult> {
        let dto = try req.content.decode(ReqSendSysSms.self)
        let result = try await SmsMgmtService.sendSms(req, mobile: dto.mobile, templateCode: dto.templateCode, params: dto.params)
        return DataResponse(result)
    }
}
