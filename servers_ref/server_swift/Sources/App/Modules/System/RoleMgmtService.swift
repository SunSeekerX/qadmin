import SQLKit
import Vapor

// 角色管理服务（CRUD + 菜单/部门关联 + 角色下用户分配 + 缓存失效）。raw SQL，显式列别名。
// 逐字对齐 NestJS sys_role.service.ts；超管角色(role_key='admin'/role_id=1)受保护；关联表 delete+insert。
enum RoleService {
    // ===== 列表 =====
    static func list(_ req: Request, _ dto: ReqSysRoleList) async throws -> (rows: [SysRoleVO], total: Int) {
        let sql = req.sql
        let tenantId = req.currentTenantId
        var whereFrag: SQLQueryString = " WHERE del_flag = '0'"
        if let roleName = dto.roleName, !roleName.isEmpty { whereFrag += " AND role_name LIKE \(bind: "%\(roleName)%")" }
        if let roleKey = dto.roleKey, !roleKey.isEmpty { whereFrag += " AND role_key LIKE \(bind: "%\(roleKey)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }
        if let begin = dto.params?.beginTime, let utc = BizTime.beginToUtc(begin) { whereFrag += " AND create_time >= \(bind: utc)" }
        if let end = dto.params?.endTime, let utc = BizTime.endToUtc(end) { whereFrag += " AND create_time <= \(bind: utc)" }
        whereFrag += SqlUtil.tenantAnd("sys_role", tenantId)

        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_role"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT role_id AS roleId, role_name AS roleName, role_key AS roleKey, role_sort AS roleSort,
                   status, create_by AS createBy, create_time AS createTime, remark
            FROM sys_role
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY role_sort ASC, create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysRoleVO.self)
        return (rows, total)
    }

    // ===== 详情（含 menu_check_strictly/dept_check_strictly/data_scope） =====
    static func findById(_ req: Request, roleId: Int) async throws -> SysRoleVO? {
        var query: SQLQueryString = """
            SELECT role_id AS roleId, role_name AS roleName, role_key AS roleKey, role_sort AS roleSort,
                   data_scope AS dataScope, menu_check_strictly AS menuCheckStrictly, dept_check_strictly AS deptCheckStrictly,
                   status, create_by AS createBy, create_time AS createTime, remark
            FROM sys_role WHERE role_id = \(bind: roleId) AND del_flag = '0'
            """
        query += SqlUtil.tenantAnd("sys_role", req.currentTenantId)
        query += " LIMIT 1"
        return try await req.sql.raw(query).first(decoding: SysRoleVO.self)
    }

    // ===== 新增/编辑（含 sys_role_menu 重建 + 失效相关用户登录态） =====
    static func addOrUpdate(_ req: Request, _ dto: ReqAddSysRole, operatorName: String) async throws {
        let sql = req.sql
        let tenantId = req.currentTenantId
        let menuIds = dto.menuIds ?? []
        try await assertMenusInTenant(sql, menuIds: menuIds, tenantId: tenantId)
        let now = utcNowString()

        if let roleId = dto.roleId {
            // 编辑
            guard let exist = try await findById(req, roleId: roleId) else { throw apiError("角色不存在或不属于当前租户") }
            try assertNotSuperAdminRole(roleKey: exist.roleKey, roleId: exist.roleId)
            // 校验 roleKey 在当前租户内未删除唯一，排除自身（防改成他角色的权限字符导致权限判定歧义）
            if try await existsRoleKey(sql, roleKey: dto.roleKey, tenantId: tenantId, excludeRoleId: roleId) {
                throw apiError("角色权限字符已存在，请更换")
            }
            var update: SQLQueryString = "UPDATE sys_role SET role_name = \(bind: dto.roleName), role_key = \(bind: dto.roleKey), role_sort = \(bind: dto.roleSort), status = \(bind: dto.status), update_by = \(bind: operatorName), update_time = \(bind: now)"
            if let dataScope = dto.dataScope { update += ", data_scope = \(bind: dataScope)" }
            if let mcs = dto.menuCheckStrictly { update += ", menu_check_strictly = \(bind: mcs ? 1 : 0)" }
            if let dcs = dto.deptCheckStrictly { update += ", dept_check_strictly = \(bind: dcs ? 1 : 0)" }
            if let remark = dto.remark { update += ", remark = \(bind: remark)" }
            update += " WHERE role_id = \(bind: roleId)"
            update += SqlUtil.tenantAnd("sys_role", tenantId)
            _ = try await sql.raw(update).all()
            try await replaceRoleMenus(sql, roleId: roleId, menuIds: menuIds)
            // 失效该角色下用户登录态
            try await RedisService.clearUserSessionCacheBatch(req.application.redis, userIds: try await userIdsByRoleIds(sql, roleIds: [roleId]))
        } else {
            // 新增：校验 roleKey 在当前租户内唯一（仅比对未删除行，防重复权限字符导致权限判定歧义）
            if try await existsRoleKey(sql, roleKey: dto.roleKey, tenantId: tenantId) {
                throw apiError("角色权限字符已存在，请更换")
            }
            let tid = tenantId ?? 0
            var insert: SQLQueryString = """
                INSERT INTO sys_role (role_name, role_key, role_sort, data_scope, menu_check_strictly, dept_check_strictly,
                       status, del_flag, remark, create_by, update_by, create_time, update_time, tenant_id)
                VALUES (\(bind: dto.roleName), \(bind: dto.roleKey), \(bind: dto.roleSort), \(bind: dto.dataScope ?? "1"),
                        \(bind: (dto.menuCheckStrictly ?? true) ? 1 : 0), \(bind: (dto.deptCheckStrictly ?? true) ? 1 : 0),
                        \(bind: dto.status), '0', \(bind: dto.remark ?? ""), \(bind: operatorName), \(bind: operatorName),
                        \(bind: now), \(bind: now), \(bind: tid))
                """
            _ = try await sql.raw(insert).all()
            let roleId = try await lastInsertId(sql)
            try await replaceRoleMenus(sql, roleId: roleId, menuIds: menuIds)
        }
    }

    // ===== 分配数据权限（sys_role_dept 重建 + data_scope 更新 + 失效登录态） =====
    static func updateDataScope(_ req: Request, _ dto: ReqRoleDataScope, operatorName: String) async throws {
        let sql = req.sql
        let tenantId = req.currentTenantId
        guard let exist = try await findById(req, roleId: dto.roleId) else { throw apiError("角色不存在或不属于当前租户") }
        try assertNotSuperAdminRole(roleKey: exist.roleKey, roleId: exist.roleId)
        let deptIds = dto.deptIds ?? []
        if !deptIds.isEmpty { try await assertDeptsInTenant(sql, deptIds: deptIds, tenantId: tenantId) }
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_role SET data_scope = \(bind: dto.dataScope ?? "1"), update_by = \(bind: operatorName), update_time = \(bind: now)"
        if let dcs = dto.deptCheckStrictly { update += ", dept_check_strictly = \(bind: dcs ? 1 : 0)" }
        update += " WHERE role_id = \(bind: dto.roleId)"
        update += SqlUtil.tenantAnd("sys_role", tenantId)
        _ = try await sql.raw(update).all()
        _ = try await sql.raw("DELETE FROM sys_role_dept WHERE role_id = \(bind: dto.roleId)").all()
        if !deptIds.isEmpty {
            var insert: SQLQueryString = "INSERT INTO sys_role_dept (role_id, dept_id) VALUES "
            for (index, deptId) in deptIds.enumerated() {
                insert += index == 0 ? "(\(bind: dto.roleId), \(bind: deptId))" : ", (\(bind: dto.roleId), \(bind: deptId))"
            }
            _ = try await sql.raw(insert).all()
        }
        try await RedisService.clearUserSessionCacheBatch(req.application.redis, userIds: try await userIdsByRoleIds(sql, roleIds: [dto.roleId]))
    }

    // ===== 删除（软删 + 失效相关用户登录态） =====
    static func delete(_ req: Request, roleIds: [Int], operatorName: String) async throws {
        if roleIds.isEmpty { return }
        let sql = req.sql
        let targets = try await rolesByIds(sql, roleIds: roleIds, tenantId: req.currentTenantId)
        for role in targets { try assertNotSuperAdminRole(roleKey: role.roleKey, roleId: role.roleId) }
        let affected = try await userIdsByRoleIds(sql, roleIds: roleIds)
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_role SET del_flag = '2', update_by = \(bind: operatorName), update_time = \(bind: now) WHERE role_id IN ("
        update += SqlUtil.inList(roleIds)
        update += ")"
        update += SqlUtil.tenantAnd("sys_role", req.currentTenantId)
        _ = try await sql.raw(update).all()
        try await RedisService.clearUserSessionCacheBatch(req.application.redis, userIds: affected)
    }

    // ===== 改状态 =====
    static func changeStatus(_ req: Request, roleId: Int, status: String, operatorName: String) async throws {
        let sql = req.sql
        guard let exist = try await findById(req, roleId: roleId) else { throw apiError("角色不存在或不属于当前租户") }
        try assertNotSuperAdminRole(roleKey: exist.roleKey, roleId: exist.roleId)
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_role SET status = \(bind: status), update_by = \(bind: operatorName), update_time = \(bind: now) WHERE role_id = \(bind: roleId)"
        update += SqlUtil.tenantAnd("sys_role", req.currentTenantId)
        _ = try await sql.raw(update).all()
        try await RedisService.clearUserSessionCacheBatch(req.application.redis, userIds: try await userIdsByRoleIds(sql, roleIds: [roleId]))
    }

    // ===== 角色下用户分页（allocatedList / unallocatedList） =====
    // reverse=false：该角色下用户；reverse=true：不在该角色下的用户
    static func allocatedList(_ req: Request, _ dto: ReqAllocatedList, reverse: Bool) async throws -> (rows: [SysUserVO], total: Int) {
        let sql = req.sql
        let tenantId = req.currentTenantId
        var whereFrag: SQLQueryString = " WHERE u.del_flag = '0'"
        if let userName = dto.userName, !userName.isEmpty { whereFrag += " AND u.user_name LIKE \(bind: "%\(userName)%")" }
        if let phone = dto.phonenumber, !phone.isEmpty { whereFrag += " AND u.phonenumber LIKE \(bind: "%\(phone)%")" }
        whereFrag += SqlUtil.tenantAnd("u", tenantId)
        if reverse {
            whereFrag += " AND u.user_id NOT IN (SELECT ur.user_id FROM sys_user_role ur WHERE ur.role_id = \(bind: dto.roleId))"
        } else {
            whereFrag += " AND u.user_id IN (SELECT ur.user_id FROM sys_user_role ur WHERE ur.role_id = \(bind: dto.roleId))"
        }
        var countQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_user u"
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0
        var rowsQuery: SQLQueryString = """
            SELECT u.user_id AS userId, u.user_name AS userName, u.nick_name AS nickName,
                   u.email, u.phonenumber, u.sex, u.avatar, u.status,
                   u.dept_dept_id AS deptId, u.create_by AS createBy, u.create_time AS createTime, u.remark
            FROM sys_user u
            """
        rowsQuery += whereFrag
        rowsQuery += " ORDER BY u.create_time ASC"
        if dto.limit > 0 { rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)") }
        let rows = try await sql.raw(rowsQuery).all(decoding: SysUserVO.self)
        return (rows, total)
    }

    // ===== 给角色增减用户（authUser selectAll/cancel/cancelAll） =====
    static func selectAll(_ req: Request, roleId: Int, userIds: [Int]) async throws {
        let sql = req.sql
        try await assertNotSuperAdminRoleId(sql, roleId: roleId)
        try await assertRoleAndUsersSameTenant(sql, roleId: roleId, userIds: userIds, tenantId: req.currentTenantId)
        if !userIds.isEmpty {
            var insert: SQLQueryString = "INSERT INTO sys_user_role (user_id, role_id) VALUES "
            for (index, userId) in userIds.enumerated() {
                insert += index == 0 ? "(\(bind: userId), \(bind: roleId))" : ", (\(bind: userId), \(bind: roleId))"
            }
            _ = try await sql.raw(insert).all()
        }
        try await RedisService.clearUserSessionCacheBatch(req.application.redis, userIds: userIds)
    }

    static func cancel(_ req: Request, roleId: Int, userIds: [Int]) async throws {
        let sql = req.sql
        try await assertNotSuperAdminRoleId(sql, roleId: roleId)
        try await assertRoleAndUsersSameTenant(sql, roleId: roleId, userIds: userIds, tenantId: req.currentTenantId)
        if !userIds.isEmpty {
            var del: SQLQueryString = "DELETE FROM sys_user_role WHERE role_id = \(bind: roleId) AND user_id IN ("
            del += SqlUtil.inList(userIds)
            del += ")"
            _ = try await sql.raw(del).all()
        }
        try await RedisService.clearUserSessionCacheBatch(req.application.redis, userIds: userIds)
    }

    // ===== 私有辅助 =====

    private static func replaceRoleMenus(_ sql: SQLDatabase, roleId: Int, menuIds: [Int]) async throws {
        _ = try await sql.raw("DELETE FROM sys_role_menu WHERE role_id = \(bind: roleId)").all()
        if !menuIds.isEmpty {
            var insert: SQLQueryString = "INSERT INTO sys_role_menu (role_id, menu_id) VALUES "
            for (index, menuId) in menuIds.enumerated() {
                insert += index == 0 ? "(\(bind: roleId), \(bind: menuId))" : ", (\(bind: roleId), \(bind: menuId))"
            }
            _ = try await sql.raw(insert).all()
        }
    }

    // 角色下所有用户 id（失效登录态用）
    private static func userIdsByRoleIds(_ sql: SQLDatabase, roleIds: [Int]) async throws -> [Int] {
        if roleIds.isEmpty { return [] }
        var query: SQLQueryString = "SELECT DISTINCT user_id AS id FROM sys_user_role WHERE role_id IN ("
        query += SqlUtil.inList(roleIds)
        query += ")"
        return try await sql.raw(query).all().compactMap { try? $0.decode(column: "id", as: Int.self) }
    }

    // roleKey 当前租户内未删除唯一性校验（新增/编辑用；excludeRoleId 排除自身，编辑时不改 key 不误撞自己）
    private static func existsRoleKey(_ sql: SQLDatabase, roleKey: String, tenantId: Int?, excludeRoleId: Int? = nil) async throws -> Bool {
        var query: SQLQueryString = "SELECT role_id AS roleId FROM sys_role WHERE role_key = \(bind: roleKey) AND del_flag = '0'"
        if let excludeRoleId { query += " AND role_id <> \(bind: excludeRoleId)" }
        query += SqlUtil.tenantAnd("sys_role", tenantId)
        query += " LIMIT 1"
        return try await sql.raw(query).first() != nil
    }

    private static func rolesByIds(_ sql: SQLDatabase, roleIds: [Int], tenantId: Int?) async throws -> [SysRoleVO] {
        if roleIds.isEmpty { return [] }
        var query: SQLQueryString = "SELECT role_id AS roleId, role_name AS roleName, role_key AS roleKey, role_sort AS roleSort, status FROM sys_role WHERE del_flag = '0' AND role_id IN ("
        query += SqlUtil.inList(roleIds)
        query += ")"
        query += SqlUtil.tenantAnd("sys_role", tenantId)
        return try await sql.raw(query).all(decoding: SysRoleVO.self)
    }

    // 超管角色受保护（role_key='admin' 或 role_id=1）
    private static func assertNotSuperAdminRole(roleKey: String, roleId: Int) throws {
        if roleKey == "admin" || roleId == 1 {
            throw apiError("超级管理员角色受保护，不允许修改或删除")
        }
    }

    private static func assertNotSuperAdminRoleId(_ sql: SQLDatabase, roleId: Int) async throws {
        let query: SQLQueryString = "SELECT role_key AS roleKey, role_id AS roleId FROM sys_role WHERE role_id = \(bind: roleId) LIMIT 1"
        if let row = try await sql.raw(query).first() {
            let roleKey = (try? row.decode(column: "roleKey", as: String.self)) ?? ""
            let rid = (try? row.decode(column: "roleId", as: Int.self)) ?? 0
            if roleKey == "admin" || rid == 1 { throw apiError("超级管理员角色受保护，不允许修改或删除") }
        }
    }

    // 菜单归属当前租户校验（套餐范围；系统租户/关闭多租户不限）
    private static func assertMenusInTenant(_ sql: SQLDatabase, menuIds: [Int], tenantId: Int?) async throws {
        guard let tenantId, tenantId != 0, !menuIds.isEmpty else { return }
        // 取租户套餐 menu_ids（JSON 列），超出则拒绝
        let tenantQuery: SQLQueryString = "SELECT package_id AS pid FROM sys_tenant WHERE tenant_id = \(bind: tenantId) AND del_flag = '0' LIMIT 1"
        guard let packageId = try await sql.raw(tenantQuery).first()?.decode(column: "pid", as: Int.self) else { return }
        let pkgQuery: SQLQueryString = "SELECT menu_ids AS menuIds FROM sys_tenant_package WHERE package_id = \(bind: packageId) AND del_flag = '0' LIMIT 1"
        guard let json = try await sql.raw(pkgQuery).first()?.decode(column: "menuIds", as: String.self),
              let data = json.data(using: .utf8),
              let allowed = try? JSONDecoder().decode([Int].self, from: data) else { return }
        let allowedSet = Set(allowed)
        if menuIds.contains(where: { !allowedSet.contains($0) }) { throw apiError("所选菜单超出当前租户套餐范围") }
    }

    private static func assertDeptsInTenant(_ sql: SQLDatabase, deptIds: [Int], tenantId: Int?) async throws {
        if deptIds.isEmpty { return }
        var query: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_dept WHERE del_flag = '0' AND dept_id IN ("
        query += SqlUtil.inList(deptIds)
        query += ")"
        query += SqlUtil.tenantAnd("sys_dept", tenantId)
        let cnt = try await sql.raw(query).first()?.decode(column: "cnt", as: Int.self) ?? 0
        if cnt != deptIds.count { throw apiError("存在不属于当前租户的部门，操作被拒绝") }
    }

    // 角色与待绑定用户同租户校验
    private static func assertRoleAndUsersSameTenant(_ sql: SQLDatabase, roleId: Int, userIds: [Int], tenantId: Int?) async throws {
        guard let tenantId else { return }
        let roleQuery: SQLQueryString = "SELECT tenant_id AS tid FROM sys_role WHERE role_id = \(bind: roleId) LIMIT 1"
        let roleTid = try await sql.raw(roleQuery).first()?.decode(column: "tid", as: Int.self)
        if roleTid == nil || roleTid != tenantId { throw apiError("角色不存在或不属于当前租户") }
        if userIds.isEmpty { return }
        var userQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_user WHERE tenant_id = \(bind: tenantId) AND user_id IN ("
        userQuery += SqlUtil.inList(userIds)
        userQuery += ")"
        let cnt = try await sql.raw(userQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0
        if cnt != userIds.count { throw apiError("存在不属于当前租户的用户，操作被拒绝") }
    }
}
