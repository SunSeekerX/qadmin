import Vapor

// 租户公开端点（system/tenant 下，登录前可访问，对齐 NestJS @Public() 标注的端点）。
// 注册在未鉴权路由组。固定子路径先于任何通配；这些端点不走 PlatformAdminGuard。
struct TenantPublicController: RouteCollection {
    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("system", "tenant")

        group.get("simple-list", use: simpleList)
        group.get("get-id-by-website", use: getIdByWebsite)
        group.get("get-id-by-name", use: getIdByName)
        group.post("register", use: register)
    }

    func simpleList(_ req: Request) async throws -> DataResponse<[SysTenantSimpleVO]> {
        DataResponse(try await TenantMgmtService.getSimpleList(req))
    }

    func getIdByWebsite(_ req: Request) async throws -> ScalarIntResponse {
        let website = req.query[String.self, at: "website"] ?? ""
        return ScalarIntResponse(try await TenantMgmtService.getTenantIdByWebsite(req, website: website))
    }

    func getIdByName(_ req: Request) async throws -> ScalarIntResponse {
        let name = req.query[String.self, at: "name"] ?? ""
        return ScalarIntResponse(try await TenantMgmtService.getTenantIdByName(req, name: name))
    }

    func register(_ req: Request) async throws -> OkResponse {
        let dto = try req.content.decode(ReqRegisterSysTenant.self)
        try await TenantMgmtService.registerTenant(req, dto)
        return OkResponse()
    }
}
