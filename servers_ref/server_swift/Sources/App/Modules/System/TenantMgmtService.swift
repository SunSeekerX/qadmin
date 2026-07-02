import Redis
import SQLKit
import Vapor

// 租户管理服务（CRUD + 自助注册 + 套餐菜单级联更新角色权限）。raw SQL。
// 逐字对齐 NestJS sys_tenant.service.ts。租户全局（平台超管操作，TenantIgnore），软删 del_flag。
// 系统租户 package_id=0 禁改禁删。createTenant：建租户 → 建管理员角色(tenant_admin)+角色菜单 → 建管理员用户+用户角色 → 回填 contactUserId。
// Swift 无 runWithTenant：raw SQL 显式写 tenant_id。
enum TenantMgmtService {
    static let packageIdSystem = 0

    static func list(_ req: Request, _ dto: ReqSysTenantList) async throws -> (rows: [SysTenantVO], total: Int) {
        let sql = req.sql
        var whereFrag: SQLQueryString = " WHERE del_flag = '0'"
        if let name = dto.name, !name.isEmpty { whereFrag += " AND name LIKE \(bind: "%\(name)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_tenant"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT tenant_id AS tenantId, name, contact_name AS contactName, contact_mobile AS contactMobile, website,
                   contact_user_id AS contactUserId, status, package_id AS packageId, expire_time AS expireTime,
                   account_count AS accountCount, create_by AS createBy, create_time AS createTime, remark
            FROM sys_tenant
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysTenantVO.self)
        return (rows, total)
    }

    static func findById(_ req: Request, tenantId: Int) async throws -> SysTenantVO? {
        let query: SQLQueryString = """
            SELECT tenant_id AS tenantId, name, contact_name AS contactName, contact_mobile AS contactMobile, website,
                   contact_user_id AS contactUserId, status, package_id AS packageId, expire_time AS expireTime,
                   account_count AS accountCount, create_by AS createBy, create_time AS createTime, remark
            FROM sys_tenant WHERE tenant_id = \(bind: tenantId) AND del_flag = '0' LIMIT 1
            """
        return try await req.sql.raw(query).first(decoding: SysTenantVO.self)
    }

    // 启用租户列表（登录下拉，公开）
    static func getSimpleList(_ req: Request) async throws -> [SysTenantSimpleVO] {
        let query: SQLQueryString = "SELECT tenant_id AS tenantId, name FROM sys_tenant WHERE del_flag = '0' AND status = '0' ORDER BY create_time ASC"
        return try await req.sql.raw(query).all(decoding: SysTenantSimpleVO.self)
    }

    // 按域名取启用租户编号（登录页自动定位，公开）
    static func getTenantIdByWebsite(_ req: Request, website: String) async throws -> Int? {
        if website.isEmpty { return nil }
        let query: SQLQueryString = "SELECT tenant_id AS tenantId FROM sys_tenant WHERE website = \(bind: website) AND del_flag = '0' AND status = '0' ORDER BY tenant_id ASC LIMIT 1"
        return try await req.sql.raw(query).first()?.decode(column: "tenantId", as: Int.self)
    }

    // 按租户名取启用租户编号（公开）
    static func getTenantIdByName(_ req: Request, name: String) async throws -> Int? {
        if name.isEmpty { return nil }
        let query: SQLQueryString = "SELECT tenant_id AS tenantId FROM sys_tenant WHERE name = \(bind: name) AND del_flag = '0' AND status = '0' LIMIT 1"
        return try await req.sql.raw(query).first()?.decode(column: "tenantId", as: Int.self)
    }

    // 自助注册：受系统配置开关 + 默认套餐控制，图形验证码校验，复用 createTenant（公开）
    static func registerTenant(_ req: Request, _ dto: ReqRegisterSysTenant) async throws {
        let enabled = try await ConfigMgmtService.lazyFindByConfigKey(req, configKey: "tenant_register_enabled")
        if enabled != "true" && enabled != "1" && enabled != "Y" { throw apiError("租户注册未开放") }
        let ok = try await RedisService.verifyCaptcha(req.application.redis, uuid: dto.uuid, code: dto.code)
        if !ok { throw bizError("CAPTCHA_ERROR", lang: req.requestLang) }
        let packageIdStr = try await ConfigMgmtService.lazyFindByConfigKey(req, configKey: "tenant_register_package_id")
        guard let packageId = Int(packageIdStr), packageId > 0 else { throw apiError("租户注册套餐未配置") }
        let addDto = ReqAddSysTenant(
            name: dto.name, contactName: dto.contactName ?? "", contactMobile: dto.contactMobile ?? "",
            website: nil, status: "0", packageId: packageId, expireTime: nil, accountCount: 0,
            remark: nil, username: dto.username, password: dto.password
        )
        try await createTenant(req, addDto, createBy: "register")
    }

    // 新增租户：建租户 → 管理员角色 + 角色菜单 → 管理员用户 + 用户角色 → 回填 contactUserId
    @discardableResult
    static func createTenant(_ req: Request, _ dto: ReqAddSysTenant, createBy: String) async throws -> Int {
        let sql = req.sql
        try await validNameDuplicate(req, name: dto.name, excludeId: nil)
        try await validWebsiteDuplicate(req, website: dto.website, excludeId: nil)
        let pkg = try await TenantPackageService.validPackage(req, packageId: dto.packageId)
        let now = utcNowString()

        // 1. 建租户记录
        let insertTenant: SQLQueryString = """
            INSERT INTO sys_tenant (name, contact_name, contact_mobile, website, status, package_id, expire_time,
                   account_count, del_flag, create_by, update_by, create_time, update_time, remark)
            VALUES (\(bind: dto.name), \(bind: dto.contactName ?? ""), \(bind: dto.contactMobile ?? ""), \(bind: dto.website),
                    \(bind: dto.status ?? "0"), \(bind: dto.packageId), \(bind: dto.expireTime), \(bind: dto.accountCount ?? 0),
                    '0', \(bind: createBy), \(bind: createBy), \(bind: now), \(bind: now), \(bind: dto.remark ?? ""))
            """
        _ = try await sql.raw(insertTenant).all()
        let tenantId = try await lastInsertId(sql)

        // 2. 建管理员角色（tenant_admin，非 admin：权限由套餐菜单计算限定本租户）+ 角色菜单
        let insertRole: SQLQueryString = """
            INSERT INTO sys_role (role_name, role_key, role_sort, data_scope, menu_check_strictly, dept_check_strictly,
                   status, del_flag, remark, create_by, update_by, create_time, update_time, tenant_id)
            VALUES ('租户管理员', 'tenant_admin', 0, '1', 1, 1, '0', '0', '系统自动生成',
                    \(bind: createBy), \(bind: createBy), \(bind: now), \(bind: now), \(bind: tenantId))
            """
        _ = try await sql.raw(insertRole).all()
        let roleId = try await lastInsertId(sql)
        // 套餐菜单 ∩ 实际存在的菜单（对齐 NestJS menuService.listByIdArr 过滤）
        let validMenuIds = try await existingMenuIds(sql, menuIds: pkg.menuIds)
        if !validMenuIds.isEmpty {
            var insertRoleMenu: SQLQueryString = "INSERT INTO sys_role_menu (role_id, menu_id) VALUES "
            for (index, menuId) in validMenuIds.enumerated() {
                insertRoleMenu += index == 0 ? "(\(bind: roleId), \(bind: menuId))" : ", (\(bind: roleId), \(bind: menuId))"
            }
            _ = try await sql.raw(insertRoleMenu).all()
        }

        // 3. 建管理员用户 + 用户角色
        let hash = (try? Bcrypt.hash(dto.password, cost: 10)) ?? ""
        let insertUser: SQLQueryString = """
            INSERT INTO sys_user (user_name, nick_name, password, salt, status, del_flag, create_by, update_by, create_time, update_time, tenant_id)
            VALUES (\(bind: dto.username), \(bind: dto.username), \(bind: hash), '', '0', '0',
                    \(bind: createBy), \(bind: createBy), \(bind: now), \(bind: now), \(bind: tenantId))
            """
        _ = try await sql.raw(insertUser).all()
        let userId = try await lastInsertId(sql)
        _ = try await sql.raw("INSERT INTO sys_user_role (user_id, role_id) VALUES (\(bind: userId), \(bind: roleId))").all()

        // 4. 回填租户管理员用户编号
        _ = try await sql.raw("UPDATE sys_tenant SET contact_user_id = \(bind: userId), update_time = \(bind: now) WHERE tenant_id = \(bind: tenantId)").all()
        return tenantId
    }

    // 编辑租户；套餐变化时级联更新该租户角色权限
    static func updateTenant(_ req: Request, _ dto: ReqUpdateSysTenant, operatorName: String) async throws {
        let sql = req.sql
        guard let old = try await findById(req, tenantId: dto.tenantId) else { throw apiError("租户不存在") }
        if old.packageId == packageIdSystem { throw apiError("系统租户不允许修改") }
        try await validNameDuplicate(req, name: dto.name, excludeId: dto.tenantId)
        try await validWebsiteDuplicate(req, website: dto.website, excludeId: dto.tenantId)
        let pkg = try await TenantPackageService.validPackage(req, packageId: dto.packageId)
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_tenant SET name = \(bind: dto.name), contact_name = \(bind: dto.contactName ?? ""), contact_mobile = \(bind: dto.contactMobile ?? ""), website = \(bind: dto.website), status = \(bind: dto.status ?? "0"), package_id = \(bind: dto.packageId), expire_time = \(bind: dto.expireTime), account_count = \(bind: dto.accountCount ?? 0), update_by = \(bind: operatorName), update_time = \(bind: now)"
        if let remark = dto.remark { update += ", remark = \(bind: remark)" }
        update += " WHERE tenant_id = \(bind: dto.tenantId)"
        _ = try await sql.raw(update).all()
        if old.packageId != dto.packageId { try await updateTenantRoleMenu(req, tenantId: dto.tenantId, menuIds: pkg.menuIds) }
    }

    // 删除租户（系统租户禁删）
    static func deleteTenant(_ req: Request, tenantIds: [Int], operatorName: String) async throws {
        if tenantIds.isEmpty { return }
        for tenantId in tenantIds {
            if let tenant = try await findById(req, tenantId: tenantId), tenant.packageId == packageIdSystem {
                throw apiError("系统租户不允许删除")
            }
        }
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_tenant SET del_flag = '2', update_by = \(bind: operatorName), update_time = \(bind: now) WHERE tenant_id IN ("
        update += SqlUtil.inList(tenantIds)
        update += ")"
        _ = try await req.sql.raw(update).all()
    }

    // 统计仍在使用某套餐的租户数（删套餐前校验，防悬空 package_id）
    static func countByPackageId(_ req: Request, packageId: Int) async throws -> Int {
        let query: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_tenant WHERE package_id = \(bind: packageId) AND del_flag = '0'"
        return try await req.sql.raw(query).first()?.decode(column: "cnt", as: Int.self) ?? 0
    }

    // 套餐菜单变更入口：更新所有用该套餐的租户
    static func onPackageMenuChange(_ req: Request, packageId: Int, menuIds: [Int]) async throws {
        let query: SQLQueryString = "SELECT tenant_id AS tenantId FROM sys_tenant WHERE package_id = \(bind: packageId) AND del_flag = '0'"
        let tenantIds = try await req.sql.raw(query).all().compactMap { try? $0.decode(column: "tenantId", as: Int.self) }
        for tenantId in tenantIds { try await updateTenantRoleMenu(req, tenantId: tenantId, menuIds: menuIds) }
    }

    // 套餐菜单变更时级联更新某租户角色权限：管理员角色替换为套餐菜单，其他角色取交集
    static func updateTenantRoleMenu(_ req: Request, tenantId: Int, menuIds: [Int]) async throws {
        let sql = req.sql
        let validMenuIds = try await existingMenuIds(sql, menuIds: menuIds)
        let allowedSet = Set(validMenuIds)
        let now = utcNowString()
        let roleQuery: SQLQueryString = "SELECT role_id AS roleId, role_key AS roleKey FROM sys_role WHERE tenant_id = \(bind: tenantId) AND del_flag = '0'"
        let roles = try await sql.raw(roleQuery).all()
        for role in roles {
            let roleId = (try? role.decode(column: "roleId", as: Int.self)) ?? 0
            let roleKey = (try? role.decode(column: "roleKey", as: String.self)) ?? ""
            var newMenuIds: [Int]
            if roleKey == "tenant_admin" {
                newMenuIds = validMenuIds
            } else {
                let existing = try await sql.raw("SELECT menu_id AS menuId FROM sys_role_menu WHERE role_id = \(bind: roleId)").all().compactMap { try? $0.decode(column: "menuId", as: Int.self) }
                newMenuIds = existing.filter { allowedSet.contains($0) }
            }
            _ = try await sql.raw("DELETE FROM sys_role_menu WHERE role_id = \(bind: roleId)").all()
            if !newMenuIds.isEmpty {
                var insert: SQLQueryString = "INSERT INTO sys_role_menu (role_id, menu_id) VALUES "
                for (index, menuId) in newMenuIds.enumerated() {
                    insert += index == 0 ? "(\(bind: roleId), \(bind: menuId))" : ", (\(bind: roleId), \(bind: menuId))"
                }
                _ = try await sql.raw(insert).all()
            }
            _ = try await sql.raw("UPDATE sys_role SET update_time = \(bind: now) WHERE role_id = \(bind: roleId)").all()
        }
    }

    // ===== 私有辅助 =====

    private static func existingMenuIds(_ sql: SQLDatabase, menuIds: [Int]) async throws -> [Int] {
        if menuIds.isEmpty { return [] }
        var query: SQLQueryString = "SELECT menu_id AS menuId FROM sys_menu WHERE menu_id IN ("
        query += SqlUtil.inList(menuIds)
        query += ")"
        return try await sql.raw(query).all().compactMap { try? $0.decode(column: "menuId", as: Int.self) }
    }

    private static func validNameDuplicate(_ req: Request, name: String, excludeId: Int?) async throws {
        var query: SQLQueryString = "SELECT tenant_id AS tenantId FROM sys_tenant WHERE name = \(bind: name) AND del_flag = '0'"
        if let excludeId { query += " AND tenant_id <> \(bind: excludeId)" }
        query += " LIMIT 1"
        if try await req.sql.raw(query).first() != nil { throw apiError("租户名已存在，请更换") }
    }

    private static func validWebsiteDuplicate(_ req: Request, website: String?, excludeId: Int?) async throws {
        guard let website, !website.isEmpty else { return }
        var query: SQLQueryString = "SELECT tenant_id AS tenantId FROM sys_tenant WHERE website = \(bind: website) AND del_flag = '0'"
        if let excludeId { query += " AND tenant_id <> \(bind: excludeId)" }
        query += " LIMIT 1"
        if try await req.sql.raw(query).first() != nil { throw apiError("该域名已被其他租户绑定，请更换") }
    }
}
