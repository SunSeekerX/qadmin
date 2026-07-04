import Foundation
import SQLKit
import Vapor

// 导航服务 —— 行为对齐 NestJS modules_biz/nav/nav.service.ts。
// 分类 biz_nav_category / 网站 biz_nav_website（网站表 categoryId 列为 camelCase，raw SQL 须照写）。
// nav 为全局表，无 tenant 隔离。raw SQL + 显式列别名。
enum NavService {
    // ========== 分类 ==========

    // 全部分类（sort 升序）
    static func getCategories(_ sql: SQLDatabase) async throws -> [NavCategoryVO] {
        try await sql.raw("SELECT id, name, sort FROM biz_nav_category ORDER BY sort ASC").all(decoding: NavCategoryVO.self)
    }

    // 分页分类（sort ASC, create_time ASC）
    static func getCategoriesPaging(_ sql: SQLDatabase, limit: Int, offset: Int) async throws -> (rows: [NavCategoryVO], total: Int) {
        let total = try await sql.raw("SELECT COUNT(*) AS cnt FROM biz_nav_category").first()?.decode(column: "cnt", as: Int.self) ?? 0
        var query: SQLQueryString = "SELECT id, name, sort FROM biz_nav_category ORDER BY sort ASC, create_time ASC"
        if limit > 0 { query += SQLQueryString(stringLiteral: " LIMIT \(limit) OFFSET \(offset)") }
        let rows = try await sql.raw(query).all(decoding: NavCategoryVO.self)
        return (rows, total)
    }

    static func getCategoryById(_ sql: SQLDatabase, id: Int) async throws -> NavCategoryVO {
        guard let row = try await sql.raw("SELECT id, name, sort FROM biz_nav_category WHERE id = \(bind: id) LIMIT 1").first(decoding: NavCategoryVO.self) else {
            throw apiError("分类ID \(id) 不存在")
        }
        return row
    }

    static func createCategory(_ sql: SQLDatabase, _ dto: ReqCreateNavCategory, operatorName: String) async throws -> NavCategoryVO {
        let now = utcNowString()
        let sort = dto.sort ?? 0
        let insert: SQLQueryString = """
            INSERT INTO biz_nav_category (name, sort, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.name), \(bind: sort), \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: dto.remark ?? ""))
            """
        _ = try await sql.raw(insert).all()
        let id = try await lastInsertId(sql)
        return try await getCategoryById(sql, id: id)
    }

    static func updateCategory(_ sql: SQLDatabase, id: Int, _ dto: ReqUpdateNavCategory, operatorName: String) async throws -> NavCategoryVO {
        _ = try await getCategoryById(sql, id: id) // 存在性校验
        var update: SQLQueryString = "UPDATE biz_nav_category SET update_by = \(bind: operatorName), update_time = \(bind: utcNowString())"
        if let name = dto.name { update += ", name = \(bind: name)" }
        if let sort = dto.sort { update += ", sort = \(bind: sort)" }
        if let remark = dto.remark { update += ", remark = \(bind: remark)" }
        update += " WHERE id = \(bind: id)"
        _ = try await sql.raw(update).all()
        return try await getCategoryById(sql, id: id)
    }

    // 删除分类 + 该分类下所有网站
    static func deleteCategory(_ sql: SQLDatabase, id: Int) async throws {
        _ = try await getCategoryById(sql, id: id) // 存在性校验
        _ = try await sql.raw("DELETE FROM biz_nav_website WHERE categoryId = \(bind: id)").all()
        _ = try await sql.raw("DELETE FROM biz_nav_category WHERE id = \(bind: id)").all()
    }

    // 批量删除分类 + 其下网站
    static func deleteCategoryByIds(_ sql: SQLDatabase, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var delWeb: SQLQueryString = "DELETE FROM biz_nav_website WHERE categoryId IN ("
        delWeb += SqlUtil.inList(ids)
        delWeb += ")"
        _ = try await sql.raw(delWeb).all()
        var delCat: SQLQueryString = "DELETE FROM biz_nav_category WHERE id IN ("
        delCat += SqlUtil.inList(ids)
        delCat += ")"
        _ = try await sql.raw(delCat).all()
    }

    // ========== 网站 ==========

    static func getWebsites(_ sql: SQLDatabase) async throws -> [NavWebsiteVO] {
        try await sql.raw("SELECT id, name, description, url, color, sort, categoryId FROM biz_nav_website ORDER BY sort ASC").all(decoding: NavWebsiteVO.self)
    }

    static func getWebsiteById(_ sql: SQLDatabase, id: Int) async throws -> NavWebsiteVO {
        guard let row = try await sql.raw("SELECT id, name, description, url, color, sort, categoryId FROM biz_nav_website WHERE id = \(bind: id) LIMIT 1").first(decoding: NavWebsiteVO.self) else {
            throw apiError("网站ID \(id) 不存在")
        }
        return row
    }

    static func getWebsitesByCategory(_ sql: SQLDatabase, categoryId: Int) async throws -> [NavWebsiteVO] {
        try await sql.raw("SELECT id, name, description, url, color, sort, categoryId FROM biz_nav_website WHERE categoryId = \(bind: categoryId) ORDER BY sort ASC").all(decoding: NavWebsiteVO.self)
    }

    static func getWebsitesByCategoryPaging(_ sql: SQLDatabase, categoryId: Int, limit: Int, offset: Int) async throws -> (rows: [NavWebsiteVO], total: Int) {
        let total = try await sql.raw("SELECT COUNT(*) AS cnt FROM biz_nav_website WHERE categoryId = \(bind: categoryId)").first()?.decode(column: "cnt", as: Int.self) ?? 0
        var query: SQLQueryString = "SELECT id, name, description, url, color, sort, categoryId FROM biz_nav_website WHERE categoryId = \(bind: categoryId) ORDER BY sort ASC, create_time ASC"
        if limit > 0 { query += SQLQueryString(stringLiteral: " LIMIT \(limit) OFFSET \(offset)") }
        let rows = try await sql.raw(query).all(decoding: NavWebsiteVO.self)
        return (rows, total)
    }

    static func createWebsite(_ sql: SQLDatabase, _ dto: ReqCreateNavWebsite, operatorName: String) async throws -> NavWebsiteVO {
        _ = try await getCategoryById(sql, id: dto.categoryId) // 分类存在性校验
        let now = utcNowString()
        let sort = dto.sort ?? 0
        let insert: SQLQueryString = """
            INSERT INTO biz_nav_website (name, description, url, color, sort, categoryId, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.name), \(bind: dto.description ?? ""), \(bind: dto.url), \(bind: dto.color), \(bind: sort), \(bind: dto.categoryId),
                    \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: dto.remark ?? ""))
            """
        _ = try await sql.raw(insert).all()
        let id = try await lastInsertId(sql)
        return try await getWebsiteById(sql, id: id)
    }

    static func updateWebsite(_ sql: SQLDatabase, id: Int, _ dto: ReqUpdateNavWebsite, operatorName: String) async throws -> NavWebsiteVO {
        _ = try await getWebsiteById(sql, id: id) // 存在性校验
        if let categoryId = dto.categoryId { _ = try await getCategoryById(sql, id: categoryId) } // 新分类存在性校验
        var update: SQLQueryString = "UPDATE biz_nav_website SET update_by = \(bind: operatorName), update_time = \(bind: utcNowString())"
        if let name = dto.name { update += ", name = \(bind: name)" }
        if let description = dto.description { update += ", description = \(bind: description)" }
        if let url = dto.url { update += ", url = \(bind: url)" }
        if let color = dto.color { update += ", color = \(bind: color)" }
        if let sort = dto.sort { update += ", sort = \(bind: sort)" }
        if let categoryId = dto.categoryId { update += ", categoryId = \(bind: categoryId)" }
        if let remark = dto.remark { update += ", remark = \(bind: remark)" }
        update += " WHERE id = \(bind: id)"
        _ = try await sql.raw(update).all()
        return try await getWebsiteById(sql, id: id)
    }

    static func deleteWebsiteById(_ sql: SQLDatabase, id: Int) async throws {
        _ = try await getWebsiteById(sql, id: id) // 存在性校验
        _ = try await sql.raw("DELETE FROM biz_nav_website WHERE id = \(bind: id)").all()
    }

    static func deleteWebsiteByIds(_ sql: SQLDatabase, ids: [Int]) async throws {
        if ids.isEmpty { return }
        var del: SQLQueryString = "DELETE FROM biz_nav_website WHERE id IN ("
        del += SqlUtil.inList(ids)
        del += ")"
        _ = try await sql.raw(del).all()
    }

    // 更新排序（type: category / website）
    static func updateSort(_ sql: SQLDatabase, type: String, id: Int, sort: Int) async throws {
        let table = type == "category" ? "biz_nav_category" : "biz_nav_website"
        let update: SQLQueryString = SQLQueryString(stringLiteral: "UPDATE \(table) SET sort = ") + "\(bind: sort), update_time = \(bind: utcNowString()) WHERE id = \(bind: id)"
        _ = try await sql.raw(update).all()
    }

    // ========== 聚合 / 工具 ==========

    // 完整导航数据：分类 + 其下网站（均按 sort 升序）
    static func getFullNavData(_ sql: SQLDatabase) async throws -> [NavDataItem] {
        let categories = try await getCategories(sql)
        let websites = try await getWebsites(sql)
        return categories
            .map { category in
                let items = websites
                    .filter { $0.categoryId == category.id }
                    .sorted { $0.sort < $1.sort }
                    .map { NavDataWebsite(id: $0.id, name: $0.name, description: $0.description, url: $0.url, color: $0.color, sort: $0.sort) }
                return NavDataItem(id: category.id, name: category.name, sort: category.sort, items: items)
            }
            .sorted { $0.sort < $1.sort }
    }

    // 检查 URL 是否有效（系统边界：拦截 SSRF + 设超时）。
    // [人工决策-2026-06-15 11:57:21] 字面量黑名单 + 超时的轻量防护（对齐 NestJS isBlockedSsrfHost）。
    static func checkUrl(_ req: Request, url: String) async -> Bool {
        guard let parsed = URL(string: url), let host = parsed.host else { return false }
        if isBlockedSsrfHost(host) { return false }
        do {
            let headReq = ClientRequest(method: .HEAD, url: URI(string: url), headers: [:], body: nil)
            let res = try await req.client.send(headReq)
            return res.status.code >= 200 && res.status.code < 400
        } catch {
            req.logger.report(error: error)
            return false
        }
    }

    // 获取网站图标（google favicon 服务）
    static func getFavicon(url: String) -> String {
        guard let parsed = URL(string: url), let host = parsed.host else { return "" }
        return "https://www.google.com/s2/favicons?domain=\(host)&sz=64"
    }

    // 拦截指向本机/内网/云元数据的 host，防 SSRF（按字面量判断，不做 DNS 解析；对齐 NestJS）
    private static func isBlockedSsrfHost(_ hostname: String) -> Bool {
        var host = hostname.lowercased()
        if host.hasPrefix("[") { host.removeFirst() }
        if host.hasSuffix("]") { host.removeLast() }
        if host == "localhost" || host == "::1" || host.hasSuffix(".local") || host.hasSuffix(".internal") { return true }
        let parts = host.split(separator: ".")
        guard parts.count == 4, let a = Int(parts[0]), let b = Int(parts[1]),
              Int(parts[2]) != nil, Int(parts[3]) != nil else { return false }
        if a == 0 || a == 127 || a == 10 { return true }
        if a == 172 && b >= 16 && b <= 31 { return true }
        if a == 192 && b == 168 { return true }
        if a == 169 && b == 254 { return true }
        return false
    }
}
