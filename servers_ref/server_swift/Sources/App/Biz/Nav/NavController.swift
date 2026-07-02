import Vapor

// 导航控制器（nav）。端点路径/权限串逐字对齐 NestJS modules_biz/nav/nav.controller.ts。
// data 端点公开（@Public）；分类/网站读端点仅登录；写端点按 biz:nav:add/edit/remove 权限串。
// 仿 SocialController：注册在未鉴权组，内部对受保护子路由套 JWTGuard（+ 权限串）。
// 固定子路径(categories/websites/...)先于 :type/:id 通配声明。
struct NavController: RouteCollection {
    let jwt: JWTHelper

    func boot(routes: RoutesBuilder) throws {
        let group = routes.grouped("nav")

        // ===== 公开端点（@Public）：前端展示导航数据 =====
        group.get("data", use: getNavData)

        // ===== 受保护端点（登录） =====
        let p = group.grouped(JWTGuard(jwt: jwt))

        // 分类
        p.get("categories", use: getCategoriesPaging)
        p.get("categories", ":id", use: getCategoryById)
        p.grouped(RequiresPermissions(["biz:nav:add"])).post("categories", use: createCategory)
        p.grouped(RequiresPermissions(["biz:nav:edit"])).put("categories", ":id", use: updateCategory)
        p.grouped(RequiresPermissions(["biz:nav:remove"])).delete("categories", use: bulkDeleteCategories)
        p.grouped(RequiresPermissions(["biz:nav:remove"])).delete("categories", ":id", use: deleteCategory)

        // 网站（固定子路径先于 :id）
        p.get("websites", use: getWebsites)
        p.get("categories", ":id", "websites", use: getWebsitesByCategory)
        p.get("categories", ":id", "websites", "paging", use: getWebsitesByCategoryPaging)
        p.grouped(RequiresPermissions(["biz:nav:add"])).post("websites", use: createWebsite)
        p.grouped(RequiresPermissions(["biz:nav:edit"])).put("websites", ":id", use: updateWebsite)
        p.grouped(RequiresPermissions(["biz:nav:remove"])).delete("websites", use: bulkDeleteWebsites)
        p.grouped(RequiresPermissions(["biz:nav:remove"])).delete("websites", ":id", use: deleteWebsite)

        // 排序 / 工具
        p.grouped(RequiresPermissions(["biz:nav:edit"])).put(":type", ":id", "sort", use: updateSort)
        p.get("check-url", use: checkUrl)
        p.get("favicon", use: getFavicon)
    }

    // ===== 公开 =====

    func getNavData(_ req: Request) async throws -> DataResponse<[NavDataItem]> {
        DataResponse(try await NavService.getFullNavData(req.sql))
    }

    // ===== 分类 =====

    func getCategoriesPaging(_ req: Request) async throws -> PageResponse<NavCategoryVO> {
        let dto = try req.query.decode(PageQuery.self)
        let (rows, total) = try await NavService.getCategoriesPaging(req.sql, limit: dto.limit, offset: dto.offset)
        return PageResponse(rows: rows, total: total)
    }

    func getCategoryById(_ req: Request) async throws -> DataResponse<NavCategoryVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return DataResponse(try await NavService.getCategoryById(req.sql, id: id))
    }

    func createCategory(_ req: Request) async throws -> DataResponse<NavCategoryVO> {
        let dto = try req.content.decode(ReqCreateNavCategory.self)
        return DataResponse(try await NavService.createCategory(req.sql, dto, operatorName: try await req.operatorName()))
    }

    func updateCategory(_ req: Request) async throws -> DataResponse<NavCategoryVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let dto = try req.content.decode(ReqUpdateNavCategory.self)
        return DataResponse(try await NavService.updateCategory(req.sql, id: id, dto, operatorName: try await req.operatorName()))
    }

    func deleteCategory(_ req: Request) async throws -> DataResponse<SuccessFlag> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        try await NavService.deleteCategory(req.sql, id: id)
        return DataResponse(SuccessFlag(success: true))
    }

    func bulkDeleteCategories(_ req: Request) async throws -> DataResponse<SuccessFlag> {
        let ids = try decodeIdArrayBody(req)
        try await NavService.deleteCategoryByIds(req.sql, ids: ids)
        return DataResponse(SuccessFlag(success: true))
    }

    // ===== 网站 =====

    func getWebsites(_ req: Request) async throws -> DataResponse<[NavWebsiteVO]> {
        DataResponse(try await NavService.getWebsites(req.sql))
    }

    func getWebsitesByCategory(_ req: Request) async throws -> DataResponse<[NavWebsiteVO]> {
        guard let categoryId = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        return DataResponse(try await NavService.getWebsitesByCategory(req.sql, categoryId: categoryId))
    }

    func getWebsitesByCategoryPaging(_ req: Request) async throws -> PageResponse<NavWebsiteVO> {
        guard let categoryId = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let dto = try req.query.decode(PageQuery.self)
        let (rows, total) = try await NavService.getWebsitesByCategoryPaging(req.sql, categoryId: categoryId, limit: dto.limit, offset: dto.offset)
        return PageResponse(rows: rows, total: total)
    }

    func createWebsite(_ req: Request) async throws -> DataResponse<NavWebsiteVO> {
        let dto = try req.content.decode(ReqCreateNavWebsite.self)
        return DataResponse(try await NavService.createWebsite(req.sql, dto, operatorName: try await req.operatorName()))
    }

    func updateWebsite(_ req: Request) async throws -> DataResponse<NavWebsiteVO> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let dto = try req.content.decode(ReqUpdateNavWebsite.self)
        return DataResponse(try await NavService.updateWebsite(req.sql, id: id, dto, operatorName: try await req.operatorName()))
    }

    func deleteWebsite(_ req: Request) async throws -> DataResponse<SuccessFlag> {
        guard let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        try await NavService.deleteWebsiteById(req.sql, id: id)
        return DataResponse(SuccessFlag(success: true))
    }

    func bulkDeleteWebsites(_ req: Request) async throws -> DataResponse<SuccessFlag> {
        let ids = try decodeIdArrayBody(req)
        try await NavService.deleteWebsiteByIds(req.sql, ids: ids)
        return DataResponse(SuccessFlag(success: true))
    }

    // ===== 排序 / 工具 =====

    func updateSort(_ req: Request) async throws -> DataResponse<SuccessFlag> {
        guard let type = req.parameters.get("type"), let id = req.parameters.get("id", as: Int.self) else { throw apiError("参数错误") }
        let dto = try req.content.decode(ReqNavSort.self)
        try await NavService.updateSort(req.sql, type: type == "categories" ? "category" : "website", id: id, sort: dto.sort)
        return DataResponse(SuccessFlag(success: true))
    }

    func checkUrl(_ req: Request) async throws -> DataResponse<SuccessFlag> {
        let url = req.query[String.self, at: "url"] ?? ""
        let ok = await NavService.checkUrl(req, url: url)
        return DataResponse(SuccessFlag(success: ok))
    }

    func getFavicon(_ req: Request) async throws -> ScalarStringResponse {
        let url = req.query[String.self, at: "url"] ?? ""
        return ScalarStringResponse(NavService.getFavicon(url: url))
    }
}

// body 为裸数组（DELETE categories/websites 批量删除，前端传 [1,2,3] 或 "1,2,3"）
private func decodeIdArrayBody(_ req: Request) throws -> [Int] {
    if let arr = try? req.content.decode([Int].self) { return arr }
    if let str = try? req.content.decode([String].self) { return str.compactMap { Int($0) } }
    if let raw = req.body.string {
        return raw.trimmingCharacters(in: CharacterSet(charactersIn: "[] \n")).split(separator: ",").compactMap { Int($0.trimmingCharacters(in: .whitespaces)) }
    }
    return []
}

// 分页查询参数（pageNum/pageSize → limit/offset）
struct PageQuery: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
}
