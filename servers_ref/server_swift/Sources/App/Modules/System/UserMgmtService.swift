import SQLKit
import Vapor

// 用户管理服务（CRUD + 角色/岗位关联 + 缓存失效）。raw SQL，显式列别名。
// 逐字对齐 NestJS sys_user.service.ts；关联表 delete+insert，无 ORM 关系；时间显式写 UTC。
// 超级管理员 user_id=1 受保护：禁停用/改角色/重置密码/删除（SUPER_ADMIN_USER_ID）。
extension UserService {
    static let superAdminUserId = 1

    // ===== 列表（含数据权限片段，别名 dept / user2，对齐 NestJS list） =====
    // 主表 sys_user 别名 `user`，INNER JOIN sys_user user2 ON user.create_by=user2.user_name（数据权限引用创建者），
    // LEFT JOIN sys_dept dept。GROUP BY user_id，ORDER BY create_time ASC。
    static func list(_ req: Request, _ dto: ReqSysUserList, dataScopeSql: String) async throws -> (rows: [SysUserVO], total: Int) {
        let sql = req.sql
        let tenantId = req.currentTenantId

        var whereFrag: SQLQueryString = " WHERE `user`.del_flag = '0'"
        if let userName = dto.userName, !userName.isEmpty {
            whereFrag += " AND `user`.user_name LIKE \(bind: "%\(userName)%")"
        }
        if let phone = dto.phonenumber, !phone.isEmpty {
            whereFrag += " AND `user`.phonenumber LIKE \(bind: "%\(phone)%")"
        }
        if let status = dto.status, !status.isEmpty {
            whereFrag += " AND `user`.status = \(bind: status)"
        }
        if let deptId = dto.deptId, deptId > 0 {
            // 本部门及子部门（mpath 物化路径），deptId 为 Int 不可注入
            whereFrag += SQLQueryString(stringLiteral: " AND CONCAT('.', dept.mpath) LIKE '%.\(deptId).%'")
        }
        if let begin = dto.params?.beginTime, let utc = BizTime.beginToUtc(begin) {
            whereFrag += " AND `user`.create_time >= \(bind: utc)"
        }
        if let end = dto.params?.endTime, let utc = BizTime.endToUtc(end) {
            whereFrag += " AND `user`.create_time <= \(bind: utc)"
        }
        if !dataScopeSql.isEmpty {
            whereFrag += SQLQueryString(stringLiteral: " AND \(dataScopeSql)")
        }
        whereFrag += SqlUtil.tenantAnd("`user`", tenantId)

        var fromFrag: SQLQueryString = """
             FROM sys_user `user`
            INNER JOIN sys_user user2 ON `user`.create_by = user2.user_name
            LEFT JOIN sys_dept dept ON `user`.dept_dept_id = dept.dept_id
            """

        var countQuery: SQLQueryString = "SELECT COUNT(DISTINCT `user`.user_id) AS cnt"
        countQuery += fromFrag
        countQuery += whereFrag
        let total = try await sql.raw(countQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0

        var rowsQuery: SQLQueryString = """
            SELECT `user`.user_id AS userId, `user`.user_name AS userName, `user`.nick_name AS nickName,
                   `user`.email, `user`.phonenumber, `user`.sex, `user`.avatar, `user`.status,
                   `user`.dept_dept_id AS deptId, dept.dept_name AS deptName,
                   `user`.create_by AS createBy, `user`.create_time AS createTime, `user`.remark
            """
        rowsQuery += fromFrag
        rowsQuery += whereFrag
        rowsQuery += " GROUP BY `user`.user_id ORDER BY `user`.create_time ASC"
        if dto.limit > 0 {
            rowsQuery += SQLQueryString(stringLiteral: " LIMIT \(dto.limit) OFFSET \(dto.offset)")
        }
        var rows = try await sql.raw(rowsQuery).all(decoding: SysUserVO.self)
        // 装配嵌套 dept（前端读 user.dept.deptName）
        for index in rows.indices {
            if let deptId = rows[index].deptId, let name = rows[index].deptName {
                rows[index].dept = DeptBrief(deptId: deptId, deptName: name)
            }
        }
        return (rows, total)
    }

    // ===== 详情/选项 =====

    // 用户全量信息（含 dept/posts/roles 的 id），用于 one/profile/authRole
    static func userAllInfo(_ req: Request, userId: Int) async throws -> (user: SysUserVO?, postIds: [Int], roleIds: [Int]) {
        let sql = req.sql
        let tenantId = req.currentTenantId
        var query: SQLQueryString = """
            SELECT u.user_id AS userId, u.user_name AS userName, u.nick_name AS nickName,
                   u.email, u.phonenumber, u.sex, u.avatar, u.status,
                   u.dept_dept_id AS deptId, d.dept_name AS deptName,
                   u.create_by AS createBy, u.create_time AS createTime, u.remark
            FROM sys_user u
            LEFT JOIN sys_dept d ON d.dept_id = u.dept_dept_id AND d.del_flag = '0'
            WHERE u.user_id = \(bind: userId)
            """
        query += SqlUtil.tenantAnd("u", tenantId)
        query += " LIMIT 1"
        guard var user = try await sql.raw(query).first(decoding: SysUserVO.self) else {
            return (nil, [], [])
        }
        if let deptId = user.deptId, let name = user.deptName {
            user.dept = DeptBrief(deptId: deptId, deptName: name)
        }
        // 关联岗位明细（对齐 NestJS leftJoinAndMapMany user.posts：sys_user_post → sys_post，无 del_flag/status 过滤）
        let posts = try await sql.raw("""
            SELECT p.post_id AS postId, p.post_code AS postCode, p.post_name AS postName, p.post_sort AS postSort, p.status
            FROM sys_user_post up INNER JOIN sys_post p ON p.post_id = up.post_id
            WHERE up.user_id = \(bind: userId) ORDER BY p.post_sort ASC
            """).all(decoding: SysPostVO.self)
        // 关联角色明细（对齐 NestJS user.roles：sys_user_role → sys_role AND role.del_flag='0'）
        let roles = try await sql.raw("""
            SELECT r.role_id AS roleId, r.role_name AS roleName, r.role_key AS roleKey, r.role_sort AS roleSort,
                   r.status, r.create_by AS createBy, r.create_time AS createTime, r.remark
            FROM sys_user_role ur INNER JOIN sys_role r ON r.role_id = ur.role_id AND r.del_flag = '0'
            WHERE ur.user_id = \(bind: userId) ORDER BY r.role_sort ASC
            """).all(decoding: SysRoleVO.self)
        user.posts = posts
        user.roles = roles
        // postIds/roleIds 从明细派生（对齐 NestJS one() user.posts.map / user.roles.map）
        let postIds = posts.map { $0.postId }
        let roleIds = roles.map { $0.roleId }
        return (user, postIds, roleIds)
    }

    // 岗位下拉（全部，按租户）
    static func listAllPosts(_ req: Request) async throws -> [SysPostVO] {
        var query: SQLQueryString = """
            SELECT post_id AS postId, post_code AS postCode, post_name AS postName, post_sort AS postSort, status
            FROM sys_post WHERE 1=1
            """
        query += SqlUtil.tenantAnd("sys_post", req.currentTenantId)
        query += " ORDER BY post_sort ASC"
        return try await req.sql.raw(query).all(decoding: SysPostVO.self)
    }

    // 角色下拉（未删除，按租户）
    static func listAllRoles(_ req: Request) async throws -> [SysRoleVO] {
        var query: SQLQueryString = """
            SELECT role_id AS roleId, role_name AS roleName, role_key AS roleKey, role_sort AS roleSort,
                   status, create_by AS createBy, create_time AS createTime, remark
            FROM sys_role WHERE del_flag = '0'
            """
        query += SqlUtil.tenantAnd("sys_role", req.currentTenantId)
        query += " ORDER BY role_sort ASC, create_time ASC"
        return try await req.sql.raw(query).all(decoding: SysRoleVO.self)
    }

    // ===== 写操作 =====

    // 新增用户：用户名排重 + 超管角色防授予 + dept/post/role 归属校验 + 事务写关联表
    static func addUser(_ req: Request, _ dto: ReqAddSysUser, operatorName: String) async throws {
        let sql = req.sql
        let tenantId = req.currentTenantId

        if try await existsUserName(sql, userName: dto.userName, tenantId: tenantId, excludeUserId: nil) {
            throw apiError("该用户名已存在，请更换")
        }
        try await assertNoSuperAdminRole(sql, roleIds: dto.roleIds ?? [])
        try await assertDeptInTenant(sql, deptId: dto.deptId, tenantId: tenantId)
        try await assertRolesInTenant(sql, roleIds: dto.roleIds ?? [], tenantId: tenantId)
        try await assertPostsInTenant(sql, postIds: dto.postIds ?? [], tenantId: tenantId)

        let hash = dto.password.flatMap { $0.isEmpty ? nil : try? Bcrypt.hash($0, cost: 10) } ?? ""
        let now = utcNowString()
        let tid = tenantId ?? 0

        var insert: SQLQueryString = """
            INSERT INTO sys_user (user_name, nick_name, password, salt, email, phonenumber, sex, avatar,
                   status, del_flag, dept_dept_id, remark, create_by, update_by, create_time, update_time, tenant_id)
            VALUES (\(bind: dto.userName), \(bind: dto.nickName), \(bind: hash), '',
                    \(bind: dto.email), \(bind: dto.phonenumber), \(bind: dto.sex ?? "0"), '',
                    \(bind: dto.status ?? "0"), '0', \(bind: dto.deptId), \(bind: dto.remark ?? ""),
                    \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: tid))
            """
        _ = try await sql.raw(insert).all()
        let userId = try await lastInsertId(sql)
        try await replaceUserRolesPosts(sql, userId: userId, roleIds: dto.roleIds ?? [], postIds: dto.postIds ?? [])
    }

    // 编辑用户：超管账号受保护 + 存在性/租户校验 + 用户名排重(排除自身) + 关联表 delete+insert + 失效登录态
    static func updateUser(_ req: Request, _ dto: ReqUpdateSysUser, operatorName: String) async throws {
        let sql = req.sql
        let tenantId = req.currentTenantId
        try assertNotSuperAdminUser(dto.userId)

        guard try await findById(sql, userId: dto.userId, tenantId: tenantId) != nil else {
            throw apiError("用户不存在或不属于当前租户")
        }
        if let userName = dto.userName, !userName.isEmpty {
            if try await existsUserName(sql, userName: userName, tenantId: tenantId, excludeUserId: dto.userId) {
                throw apiError("该用户名已存在，请更换")
            }
        }
        try await assertNoSuperAdminRole(sql, roleIds: dto.roleIds ?? [])
        try await assertDeptInTenant(sql, deptId: dto.deptId, tenantId: tenantId)
        try await assertRolesInTenant(sql, roleIds: dto.roleIds ?? [], tenantId: tenantId)
        try await assertPostsInTenant(sql, postIds: dto.postIds ?? [], tenantId: tenantId)

        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_user SET update_time = \(bind: now), update_by = \(bind: operatorName)"
        update += ", dept_dept_id = \(bind: dto.deptId)"
        if let nickName = dto.nickName { update += ", nick_name = \(bind: nickName)" }
        if let email = dto.email { update += ", email = \(bind: email)" }
        if let phone = dto.phonenumber { update += ", phonenumber = \(bind: phone)" }
        if let sex = dto.sex { update += ", sex = \(bind: sex)" }
        if let status = dto.status { update += ", status = \(bind: status)" }
        if let remark = dto.remark { update += ", remark = \(bind: remark)" }
        update += " WHERE user_id = \(bind: dto.userId)"
        update += SqlUtil.tenantAnd("sys_user", tenantId)
        _ = try await sql.raw(update).all()

        try await replaceUserRolesPosts(sql, userId: dto.userId, roleIds: dto.roleIds ?? [], postIds: dto.postIds ?? [])
        // 角色/部门/状态可能变，失效登录态强制重登
        try await RedisService.clearUserSessionCache(req.application.redis, userId: dto.userId)
    }

    // 删除用户（软删 del_flag='2'），超管不可删
    static func delete(_ req: Request, userIds: [Int], operatorName: String) async throws {
        if userIds.contains(superAdminUserId) { throw apiError("超级管理员账号不允许删除") }
        if userIds.isEmpty { return }
        let sql = req.sql
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_user SET del_flag = '2', update_by = \(bind: operatorName), update_time = \(bind: now) WHERE user_id IN ("
        update += SqlUtil.inList(userIds)
        update += ")"
        update += SqlUtil.tenantAnd("sys_user", req.currentTenantId)
        _ = try await sql.raw(update).all()
        try await RedisService.clearUserSessionCacheBatch(req.application.redis, userIds: userIds)
    }

    // 重置密码，超管受保护，失效登录态
    static func resetPwd(_ req: Request, userId: Int, password: String, operatorName: String) async throws {
        try assertNotSuperAdminUser(userId)
        let sql = req.sql
        guard let _ = try await findById(sql, userId: userId, tenantId: req.currentTenantId) else {
            throw apiError("用户不存在或不属于当前租户")
        }
        let hash = try Bcrypt.hash(password, cost: 10)
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_user SET password = \(bind: hash), salt = '', update_by = \(bind: operatorName), update_time = \(bind: now) WHERE user_id = \(bind: userId)"
        update += SqlUtil.tenantAnd("sys_user", req.currentTenantId)
        _ = try await sql.raw(update).all()
        try await RedisService.clearUserSessionCache(req.application.redis, userId: userId)
    }

    // 改状态，超管受保护，失效登录态
    static func changeStatus(_ req: Request, userId: Int, status: String, operatorName: String) async throws {
        try assertNotSuperAdminUser(userId)
        let sql = req.sql
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_user SET status = \(bind: status), update_by = \(bind: operatorName), update_time = \(bind: now) WHERE user_id = \(bind: userId)"
        update += SqlUtil.tenantAnd("sys_user", req.currentTenantId)
        _ = try await sql.raw(update).all()
        try await RedisService.clearUserSessionCache(req.application.redis, userId: userId)
    }

    // 给用户分配角色（authRole）：超管账号/角色受保护 + 租户校验 + 关联表重建 + 失效登录态
    static func updateAuthRole(_ req: Request, userId: Int, roleIds: [Int], operatorName: String) async throws {
        try assertNotSuperAdminUser(userId)
        let sql = req.sql
        let tenantId = req.currentTenantId
        try await assertNoSuperAdminRole(sql, roleIds: roleIds)
        guard let _ = try await findById(sql, userId: userId, tenantId: tenantId) else {
            throw apiError("用户不存在或不属于当前租户")
        }
        try await assertRolesInTenant(sql, roleIds: roleIds, tenantId: tenantId)
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_user SET update_by = \(bind: operatorName), update_time = \(bind: now) WHERE user_id = \(bind: userId)"
        update += SqlUtil.tenantAnd("sys_user", tenantId)
        _ = try await sql.raw(update).all()
        _ = try await sql.raw("DELETE FROM sys_user_role WHERE user_id = \(bind: userId)").all()
        if !roleIds.isEmpty {
            var insert: SQLQueryString = "INSERT INTO sys_user_role (user_id, role_id) VALUES "
            for (index, roleId) in roleIds.enumerated() {
                insert += index == 0 ? "(\(bind: userId), \(bind: roleId))" : ", (\(bind: userId), \(bind: roleId))"
            }
            _ = try await sql.raw(insert).all()
        }
        try await RedisService.clearUserSessionCache(req.application.redis, userId: userId)
    }

    // authRole：全部角色 + 标记用户已拥有
    static func authRole(_ req: Request, userId: Int) async throws -> (user: SysUserVO?, roles: [SysRoleVO]) {
        let info = try await userAllInfo(req, userId: userId)
        let assigned = Set(info.roleIds)
        var roles = try await listAllRoles(req)
        for index in roles.indices { roles[index].flag = assigned.contains(roles[index].roleId) }
        return (info.user, roles)
    }

    // 更新本人资料（只更新传入的非 nil 字段，对齐 NestJS updataProfile 的对象展开）。按 userId + 租户过滤。
    // 不失效登录态（对齐 NestJS：仅 DB 更新，nickName 缓存随 TTL/重登自然刷新）
    static func updateProfile(
        _ req: Request, userId: Int,
        nickName: String? = nil, phonenumber: String? = nil, email: String? = nil, sex: String? = nil, avatar: String? = nil
    ) async throws {
        // 全部字段都没传则无需写库（与 NestJS 空更新等价）
        if nickName == nil && phonenumber == nil && email == nil && sex == nil && avatar == nil { return }
        var update: SQLQueryString = "UPDATE sys_user SET update_time = \(bind: utcNowString())"
        if let nickName { update += ", nick_name = \(bind: nickName)" }
        if let phonenumber { update += ", phonenumber = \(bind: phonenumber)" }
        if let email { update += ", email = \(bind: email)" }
        if let sex { update += ", sex = \(bind: sex)" }
        if let avatar { update += ", avatar = \(bind: avatar)" }
        update += " WHERE user_id = \(bind: userId)"
        update += SqlUtil.tenantAnd("sys_user", req.currentTenantId)
        _ = try await req.sql.raw(update).all()
    }

    // 更新本人密码：校验旧密码 + bcrypt 新密码 + 失效登录态强制重登。对齐 NestJS updateSelfPwd
    static func updateSelfPwd(_ req: Request, userId: Int, oldPassword: String, newPassword: String) async throws {
        guard let row = try await UserService.findById(req.sql, userId: userId) else {
            throw apiError("用户不存在")
        }
        if !(try Bcrypt.verify(oldPassword, created: row.password)) { throw apiError("旧密码错误") }
        let hash = try Bcrypt.hash(newPassword, cost: 10)
        var update: SQLQueryString = "UPDATE sys_user SET password = \(bind: hash), salt = '', update_time = \(bind: utcNowString()) WHERE user_id = \(bind: userId)"
        update += SqlUtil.tenantAnd("sys_user", req.currentTenantId)
        _ = try await req.sql.raw(update).all()
        // 调整密码后强制旧 token 失效（pv 自增），对齐 NestJS 改密码版本号
        try await RedisService.clearUserSessionCache(req.application.redis, userId: userId)
    }

    // ===== 私有辅助 =====

    // 关联表重建（delete + 批量 insert），事务由调用方保证顺序（单连接顺序执行）
    private static func replaceUserRolesPosts(_ sql: SQLDatabase, userId: Int, roleIds: [Int], postIds: [Int]) async throws {
        _ = try await sql.raw("DELETE FROM sys_user_role WHERE user_id = \(bind: userId)").all()
        _ = try await sql.raw("DELETE FROM sys_user_post WHERE user_id = \(bind: userId)").all()
        if !roleIds.isEmpty {
            var insert: SQLQueryString = "INSERT INTO sys_user_role (user_id, role_id) VALUES "
            for (index, roleId) in roleIds.enumerated() {
                insert += index == 0 ? "(\(bind: userId), \(bind: roleId))" : ", (\(bind: userId), \(bind: roleId))"
            }
            _ = try await sql.raw(insert).all()
        }
        if !postIds.isEmpty {
            var insert: SQLQueryString = "INSERT INTO sys_user_post (user_id, post_id) VALUES "
            for (index, postId) in postIds.enumerated() {
                insert += index == 0 ? "(\(bind: userId), \(bind: postId))" : ", (\(bind: userId), \(bind: postId))"
            }
            _ = try await sql.raw(insert).all()
        }
    }

    // 按 id 查用户（租户过滤，未删除）
    private static func findById(_ sql: SQLDatabase, userId: Int, tenantId: Int?) async throws -> SysUserVO? {
        var query: SQLQueryString = "SELECT user_id AS userId, user_name AS userName, nick_name AS nickName, status, dept_dept_id AS deptId, create_by AS createBy, sex FROM sys_user WHERE user_id = \(bind: userId) AND del_flag = '0'"
        query += SqlUtil.tenantAnd("sys_user", tenantId)
        query += " LIMIT 1"
        return try await sql.raw(query).first(decoding: SysUserVO.self)
    }

    // 用户名是否已被占用（同租户、未删除，可排除自身）
    private static func existsUserName(_ sql: SQLDatabase, userName: String, tenantId: Int?, excludeUserId: Int?) async throws -> Bool {
        var query: SQLQueryString = "SELECT user_id AS id FROM sys_user WHERE user_name = \(bind: userName) AND del_flag = '0'"
        query += SqlUtil.tenantAnd("sys_user", tenantId)
        if let excludeUserId { query += " AND user_id != \(bind: excludeUserId)" }
        query += " LIMIT 1"
        return try await sql.raw(query).first() != nil
    }

    // 超级管理员账号受保护
    private static func assertNotSuperAdminUser(_ userId: Int) throws {
        if userId == superAdminUserId { throw apiError("超级管理员账号受保护，不允许该操作") }
    }

    // 禁止经管理接口把超管角色(role_key='admin'/role_id=1)授予账号
    private static func assertNoSuperAdminRole(_ sql: SQLDatabase, roleIds: [Int]) async throws {
        if roleIds.isEmpty { return }
        var query: SQLQueryString = "SELECT role_id AS id FROM sys_role WHERE role_id IN ("
        query += SqlUtil.inList(roleIds)
        query += ") AND (role_key = 'admin' OR role_id = 1) LIMIT 1"
        if try await sql.raw(query).first() != nil {
            throw apiError("超级管理员角色不允许通过该接口分配")
        }
    }

    // 部门归属当前租户校验（传了才查）
    private static func assertDeptInTenant(_ sql: SQLDatabase, deptId: Int?, tenantId: Int?) async throws {
        guard let deptId, deptId > 0 else { return }
        var query: SQLQueryString = "SELECT dept_id AS id FROM sys_dept WHERE dept_id = \(bind: deptId) AND del_flag = '0'"
        query += SqlUtil.tenantAnd("sys_dept", tenantId)
        query += " LIMIT 1"
        if try await sql.raw(query).first() == nil { throw apiError("部门不存在或不属于当前租户") }
    }

    // 角色归属当前租户校验（数量必须一致）
    private static func assertRolesInTenant(_ sql: SQLDatabase, roleIds: [Int], tenantId: Int?) async throws {
        if roleIds.isEmpty { return }
        var query: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_role WHERE del_flag = '0' AND role_id IN ("
        query += SqlUtil.inList(roleIds)
        query += ")"
        query += SqlUtil.tenantAnd("sys_role", tenantId)
        let cnt = try await sql.raw(query).first()?.decode(column: "cnt", as: Int.self) ?? 0
        if cnt != roleIds.count { throw apiError("存在不属于当前租户的角色，操作被拒绝") }
    }

    // 岗位归属当前租户校验（数量必须一致）
    private static func assertPostsInTenant(_ sql: SQLDatabase, postIds: [Int], tenantId: Int?) async throws {
        if postIds.isEmpty { return }
        var query: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_post WHERE post_id IN ("
        query += SqlUtil.inList(postIds)
        query += ")"
        query += SqlUtil.tenantAnd("sys_post", tenantId)
        let cnt = try await sql.raw(query).first()?.decode(column: "cnt", as: Int.self) ?? 0
        if cnt != postIds.count { throw apiError("存在不属于当前租户的岗位，操作被拒绝") }
    }
}

// 当前 UTC 时间 "yyyy-MM-dd HH:mm:ss"（DB 存 UTC）
func utcNowString() -> String {
    let fmt = DateFormatter()
    fmt.locale = Locale(identifier: "en_US_POSIX")
    fmt.dateFormat = "yyyy-MM-dd HH:mm:ss"
    fmt.timeZone = TimeZone(identifier: "UTC")!
    return fmt.string(from: Date())
}

// MySQL LAST_INSERT_ID()
func lastInsertId(_ sql: SQLDatabase) async throws -> Int {
    try await sql.raw("SELECT LAST_INSERT_ID() AS id").first()?.decode(column: "id", as: Int.self) ?? 0
}
