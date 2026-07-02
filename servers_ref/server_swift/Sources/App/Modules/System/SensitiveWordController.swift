import Vapor

// 敏感词控制器（system/sensitive-word）。端点路径/权限串逐字对齐 NestJS sys_sensitive_word.controller.ts。
// 固定子路径(list)与 test 先于 :id 通配声明。test 端点仅需登录（无权限串，对齐 NestJS）。
struct SensitiveWordController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "sensitive-word")

        group.grouped(RequiresPermissions(["system:sensitive-word:query"])).get("list", use: list)
        group.post("test", use: test)
        group.grouped(RequiresPermissions(["system:sensitive-word:query"])).get(":id", use: detail)
        group.grouped(RequiresPermissions(["system:sensitive-word:add"])).post(use: add)
        group.grouped(RequiresPermissions(["system:sensitive-word:edit"])).put(use: update)
        group.grouped(RequiresPermissions(["system:sensitive-word:remove"])).delete(":ids", use: delete)
    }

    func list(_ req: Request) async throws -> PageResponse<SysSensitiveWordVO> {
        let dto = try req.query.decode(ReqSysSensitiveWordList.self)
        let (rows, total) = try await SensitiveWordService.shared.list(req, dto)
        return PageResponse(rows: rows, total: total)
    }

    func test(_ req: Request) async throws -> DataResponse<SensitiveTestResult> {
        let dto = try req.content.decode(ReqSysSensitiveTest.self)
        return DataResponse(try await SensitiveWordService.shared.test(req, text: dto.text))
    }

    func detail(_ req: Request) async throws -> OptionalDataResponse<SysSensitiveWordVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return OptionalDataResponse(try await SensitiveWordService.shared.findById(req, id: id))
    }

    func add(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysSensitiveWord.self)
        try req.assertMaxLen(dto.word, 64)
        try await SensitiveWordService.shared.add(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func update(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqAddSysSensitiveWord.self)
        try req.assertMaxLen(dto.word, 64)
        try await SensitiveWordService.shared.update(req, dto, operatorName: try await req.operatorName())
        return OkResponse()
    }

    func delete(_ req: Request) async throws -> OkResponse {
        try await SensitiveWordService.shared.delete(req, ids: parseIds(req, "ids"))
        return OkResponse()
    }
}
