import Vapor

// 社交登录控制器（system/social）。端点路径/权限串逐字对齐 NestJS sys_social.controller.ts。
// 公开端点（authorize-url / login）免鉴权；其余（bind/unbind/my-binds/client）走 JWTGuard。
// 仿 LoginController：注册在未鉴权组，内部对受保护子路由套 JWTGuard（+ 权限串）。
struct SocialController: RouteCollection {
    let jwt: JWTHelper

    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "social")

        // ===== 公开端点（@Public） =====
        group.get("authorize-url", use: authorizeUrl)
        group.post("login", use: login)

        // ===== 受保护端点（登录） =====
        let protected = group.grouped(JWTGuard(jwt: jwt))
        protected.post("bind", use: bind)
        protected.delete("unbind", ":type", use: unbind)
        protected.get("my-binds", use: myBinds)

        // ===== 客户端配置（登录 + 权限串） =====
        protected.grouped(RequiresPermissions(["system:social-client:query"])).get("client", "list", use: clientList)
        protected.grouped(RequiresPermissions(["system:social-client:query"])).get("client", ":id", use: clientDetail)
        protected.grouped(RequiresPermissions(["system:social-client:add"])).post("client", use: addClient)
        protected.grouped(RequiresPermissions(["system:social-client:edit"])).put("client", use: updateClient)
        protected.grouped(RequiresPermissions(["system:social-client:remove"])).delete("client", ":ids", use: deleteClient)
    }

    // ===== 公开端点 =====

    func authorizeUrl(_ req: Request) async throws -> ScalarStringResponse {
        let type = req.query[String.self, at: "type"] ?? ""
        let redirectUri = req.query[String.self, at: "redirectUri"] ?? ""
        let state = req.query[String.self, at: "state"]
        return ScalarStringResponse(try await SocialMgmtService.buildAuthorizeUrl(req, type: type, redirectUri: redirectUri, state: state))
    }

    // 社交登录：未绑定返回 { bound:false }，否则返回 { token }
    func login(_ req: Request) async throws -> Response {
        let dto = try req.content.decode(ReqSysSocialLogin.self)
        guard let userId = try await SocialMgmtService.resolveLoginUser(req, type: dto.type, code: dto.code, redirectUri: dto.redirectUri) else {
            return try await SocialUnboundResponse().encodeResponse(for: req)
        }
        let service = LoginService(req: req, jwt: jwt)
        let token = try await service.issueTokenForUserId(userId: userId)
        return try await LoginResponse(data: LoginData(token: token)).encodeResponse(for: req)
    }

    // ===== 绑定 / 解绑 =====

    func bind(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqSysSocialLogin.self)
        let userId = try req.requireUser().userId
        try await SocialMgmtService.bind(req, userId: userId, type: dto.type, code: dto.code, redirectUri: dto.redirectUri)
        return OkResponse()
    }

    func unbind(_ req: Request) async throws -> OkResponse {
        guard let type = req.parameters.get("type") else { throw apiError("参数错误") }
        let userId = try req.requireUser().userId
        try await SocialMgmtService.unbind(req, userId: userId, type: type)
        return OkResponse()
    }

    func myBinds(_ req: Request) async throws -> DataResponse<[SysSocialUserBindVO]> {
        let userId = try req.requireUser().userId
        return DataResponse(try await SocialMgmtService.myBinds(req, userId: userId))
    }

    // ===== 客户端配置 =====

    func clientList(_ req: Request) async throws -> PageResponse<SysSocialClientVO> {
        let dto = try req.query.decode(ReqSysSocialClientList.self)
        let (rows, total) = try await SocialMgmtService.clientList(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func clientDetail(_ req: Request) async throws -> OptionalDataResponse<SysSocialClientVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await SocialMgmtService.findClientById(req, id: id))
    }

    func addClient(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysSocialClient.self)
        try await SocialMgmtService.addClient(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func updateClient(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysSocialClient.self)
        try await SocialMgmtService.updateClient(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func deleteClient(_ req: Request) async throws -> OkResponse {
        try await SocialMgmtService.deleteClient(req, ids: parseIds(req, "ids"))
        return OkResponse()
    }
}
