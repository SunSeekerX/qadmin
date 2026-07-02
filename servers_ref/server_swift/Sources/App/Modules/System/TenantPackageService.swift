import SQLKit
import Vapor

// 租户套餐管理服务（CRUD + 菜单变更级联）。raw SQL；menu_ids 为 JSON 列，解码/编码为 [Int]。
// 逐字对齐 NestJS sys_tenant_package.service.ts。套餐全局（非租户隔离），软删 del_flag。
// 名称排重；删除前校验无租户在用（防悬空 package_id）；编辑时菜单变化级联更新该套餐下所有租户角色权限。
enum TenantPackageService {
    static func list(_ req: Request, _ dto: ReqSysPackageList) async throws -> (rows: [SysPackageVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE del_flag = '0'"
        if let name = dto.name, !name.isEmpty { whereFrag += " AND name LIKE \(bind: "%\(name)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_tenant_package"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = "SELECT package_id AS packageId, name, status, menu_ids AS menuIds, create_by AS createBy, create_time AS createTime, remark FROM sys_tenant_package"
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        return (try await decodePackages(sql, rowsQuery), total)
    }

    // 启用套餐列表（新增/编辑租户下拉）
    static func listEnabled(_ req: Request) async throws -> [SysPackageSimpleVO] {
        let query: SQLQueryString = "SELECT package_id AS packageId, name FROM sys_tenant_package WHERE del_flag = '0' AND status = '0' ORDER BY create_time ASC"
        return try await req.sql.raw(query).all(decoding: SysPackageSimpleVO.self)
    }

    static func findById(_ req: Request, packageId: Int) async throws -> SysPackageVO? {
        let query: SQLQueryString = "SELECT package_id AS packageId, name, status, menu_ids AS menuIds, create_by AS createBy, create_time AS createTime, remark FROM sys_tenant_package WHERE package_id = \(bind: packageId) AND del_flag = '0' LIMIT 1"
        return try await decodePackages(req.sql, query).first
    }

    // 校验套餐合法（存在/未停用），返回套餐
    static func validPackage(_ req: Request, packageId: Int) async throws -> SysPackageVO {
        guard let pkg = try await findById(req, packageId: packageId) else { throw apiError("租户套餐不存在") }
        if pkg.status == "1" { throw apiError("套餐【\(pkg.name)】已被停用") }
        return pkg
    }

    static func addPackage(_ req: Request, _ dto: ReqAddSysPackage) async throws {
        let sql = req.sql
        if try await existsName(sql, name: dto.name, excludeId: nil) { throw apiError("套餐名已存在，请更换") }
        let now = utcNowString()
        let menuJson = encodeMenuIds(dto.menuIds)
        let insert: SQLQueryString = """
            INSERT INTO sys_tenant_package (name, status, menu_ids, del_flag, create_time, update_time, remark)
            VALUES (\(bind: dto.name), \(bind: dto.status ?? "0"), \(bind: menuJson), '0', \(bind: now), \(bind: now), \(bind: dto.remark ?? ""))
            """
        _ = try await sql.raw(insert).all()
    }

    // 编辑：菜单变化时级联更新该套餐下所有租户角色权限（onMenuChange 回调）
    static func updatePackage(_ req: Request, _ dto: ReqAddSysPackage, onMenuChange: (Int, [Int]) async throws -> Void) async throws {
        let sql = req.sql
        guard let packageId = dto.packageId, let old = try await findById(req, packageId: packageId) else { throw apiError("套餐不存在") }
        if try await existsName(sql, name: dto.name, excludeId: packageId) { throw apiError("套餐名已存在，请更换") }
        let menuChanged = old.menuIds.sorted() != dto.menuIds.sorted()
        let now = utcNowString()
        let menuJson = encodeMenuIds(dto.menuIds)
        var update: SQLQueryString = "UPDATE sys_tenant_package SET name = \(bind: dto.name), status = \(bind: dto.status ?? "0"), menu_ids = \(bind: menuJson), update_time = \(bind: now)"
        if let remark = dto.remark { update += ", remark = \(bind: remark)" }
        update += " WHERE package_id = \(bind: packageId)"
        _ = try await sql.raw(update).all()
        if menuChanged { try await onMenuChange(packageId, dto.menuIds) }
    }

    // 删除：删除前校验无租户在用
    static func delete(_ req: Request, packageIds: [Int], operatorName: String, countInUse: (Int) async throws -> Int) async throws {
        if packageIds.isEmpty { return }
        for packageId in packageIds {
            let used = try await countInUse(packageId)
            if used > 0 {
                let pkg = try await findById(req, packageId: packageId)
                throw apiError("套餐【\(pkg?.name ?? String(packageId))】仍被 \(used) 个租户使用，无法删除")
            }
        }
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_tenant_package SET del_flag = '2', update_by = \(bind: operatorName), update_time = \(bind: now) WHERE package_id IN ("
        update += SqlUtil.inList(packageIds)
        update += ")"
        _ = try await req.sql.raw(update).all()
    }

    // ===== 私有辅助 =====

    private static func existsName(_ sql: SQLDatabase, name: String, excludeId: Int?) async throws -> Bool {
        var query: SQLQueryString = "SELECT package_id AS packageId FROM sys_tenant_package WHERE name = \(bind: name) AND del_flag = '0'"
        if let excludeId { query += " AND package_id <> \(bind: excludeId)" }
        query += " LIMIT 1"
        return try await sql.raw(query).first() != nil
    }

    // menu_ids JSON 列 → [Int]（DB 边界，解析失败兜底空数组）
    private static func decodePackages(_ sql: SQLDatabase, _ query: SQLQueryString) async throws -> [SysPackageVO] {
        let rows = try await sql.raw(query).all()
        return rows.map { row in
            let menuIds: [Int]
            if let json = try? row.decode(column: "menuIds", as: String.self),
               let data = json.data(using: .utf8),
               let parsed = try? JSONDecoder().decode([Int].self, from: data) {
                menuIds = parsed
            } else {
                menuIds = []
            }
            return SysPackageVO(
                packageId: (try? row.decode(column: "packageId", as: Int.self)) ?? 0,
                name: (try? row.decode(column: "name", as: String.self)) ?? "",
                status: (try? row.decode(column: "status", as: String.self)) ?? "0",
                menuIds: menuIds,
                createBy: try? row.decode(column: "createBy", as: String.self),
                createTime: try? row.decode(column: "createTime", as: Date.self),
                remark: try? row.decode(column: "remark", as: String.self)
            )
        }
    }

    private static func encodeMenuIds(_ menuIds: [Int]) -> String {
        (try? String(data: JSONEncoder().encode(menuIds), encoding: .utf8)) ?? "[]"
    }
}
