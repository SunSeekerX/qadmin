import SQLKit
import Vapor

// 用户查询服务（登录链路用）。raw SQL，显式列别名映射 Codable struct。无 Fluent 关系映射，关联在程序里做。
// 绑定用 SQLKit 的 SQLQueryString 插值 `\(bind:)`（防注入），动态片段用 `+=` 拼接。
enum UserService {
    // 登录用：对齐 NestJS findOneByUsername，过滤 del_flag='0' 且 status='0'（停用用户按"用户名或密码错误"挡掉）
    // tenantId 非 nil 时附加租户过滤（登录上下文已校验租户）
    static func findByUserName(_ sql: SQLDatabase, userName: String, tenantId: Int?) async throws -> SysUserRow? {
        var query: SQLQueryString = """
            SELECT user_id AS userId, user_name AS userName, nick_name AS nickName, password,
                   salt, status, del_flag AS delFlag, dept_dept_id AS deptDeptId,
                   allow_multi_session AS allowMultiSession, avatar, tenant_id AS tenantId
            FROM sys_user WHERE user_name = \(bind: userName) AND del_flag = '0' AND status = '0'
            """
        if let tenantId {
            query += " AND tenant_id = \(bind: tenantId)"
        }
        query += " LIMIT 1"
        return try await sql.raw(query).first(decoding: SysUserRow.self)
    }

    // 按 userId 取用户（getInfo / getRouters），忽略租户过滤（本人资料全局唯一）
    static func findById(_ sql: SQLDatabase, userId: Int) async throws -> SysUserRow? {
        let query: SQLQueryString = """
            SELECT user_id AS userId, user_name AS userName, nick_name AS nickName, password,
                   salt, status, del_flag AS delFlag, dept_dept_id AS deptDeptId,
                   allow_multi_session AS allowMultiSession, avatar, tenant_id AS tenantId
            FROM sys_user WHERE user_id = \(bind: userId) AND del_flag = '0' AND status = '0' LIMIT 1
            """
        return try await sql.raw(query).first(decoding: SysUserRow.self)
    }

    // 鉴权回源行（JWT 校验复核 del_flag/status/tenant_id），按 userId 全局查
    static func findAuthRow(_ sql: SQLDatabase, userId: Int) async throws -> AuthRow? {
        let query: SQLQueryString = """
            SELECT user_id AS userId, status, del_flag AS delFlag, tenant_id AS tenantId
            FROM sys_user WHERE user_id = \(bind: userId) LIMIT 1
            """
        return try await sql.raw(query).first(decoding: AuthRow.self)
    }

    // 用户的角色列表（program-join，无 ORM 关系）。取 del_flag='0' status='0' 的角色
    static func rolesByUserId(_ sql: SQLDatabase, userId: Int) async throws -> [SysRoleRow] {
        let query: SQLQueryString = """
            SELECT r.role_id AS roleId, r.role_key AS roleKey, r.role_name AS roleName,
                   r.data_scope AS dataScope, r.status, r.del_flag AS delFlag, r.tenant_id AS tenantId
            FROM sys_role r
            INNER JOIN sys_user_role ur ON ur.role_id = r.role_id
            WHERE ur.user_id = \(bind: userId) AND r.del_flag = '0' AND r.status = '0'
            """
        return try await sql.raw(query).all(decoding: SysRoleRow.self)
    }

    // 部门名（取 dept_id）
    static func deptName(_ sql: SQLDatabase, deptId: Int) async throws -> String? {
        let query: SQLQueryString = """
            SELECT dept_id AS deptId, dept_name AS deptName FROM sys_dept WHERE dept_id = \(bind: deptId) LIMIT 1
            """
        return try await sql.raw(query).first(decoding: SysDeptRow.self)?.deptName
    }
}
