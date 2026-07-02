import SQLKit
import Vapor

// 部门管理服务（CRUD + 树 + 数据权限树 + 角色已选）。raw SQL，显式列别名。
// 逐字对齐 NestJS sys_dept.service.ts；按租户隔离；mpath 物化路径；软删 del_flag='2'。
enum DeptService {
    // ===== 列表 =====
    static func list(_ req: Request, _ dto: ReqSysDeptList) async throws -> [SysDeptVO] {
        let tenantId = req.currentTenantId
        var whereFrag: SQLQueryString = " WHERE del_flag = '0'"
        if let deptName = dto.deptName, !deptName.isEmpty { whereFrag += " AND dept_name LIKE \(bind: "%\(deptName)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }
        whereFrag += SqlUtil.tenantAnd("sys_dept", tenantId)
        var query: SQLQueryString = """
            SELECT dept_id AS deptId, IFNULL(parent_dept_id, 0) AS parentId, dept_name AS deptName,
                   order_num AS orderNum, status, create_time AS createTime
            FROM sys_dept
            """
        query += whereFrag
        query += " ORDER BY order_num ASC, create_time ASC"
        return try await req.sql.raw(query).all(decoding: SysDeptVO.self)
    }

    // ===== 详情（原始字段） =====
    static func findRawById(_ req: Request, deptId: Int) async throws -> SysDeptVO? {
        var query: SQLQueryString = """
            SELECT dept_id AS deptId, IFNULL(parent_dept_id, 0) AS parentId, dept_name AS deptName,
                   order_num AS orderNum, status, leader, phone, email, create_time AS createTime
            FROM sys_dept WHERE del_flag = '0' AND dept_id = \(bind: deptId)
            """
        query += SqlUtil.tenantAnd("sys_dept", req.currentTenantId)
        query += " LIMIT 1"
        return try await req.sql.raw(query).first(decoding: SysDeptVO.self)
    }

    // ===== 除自身及子孙外的部门（移动父级用） =====
    static func outList(_ req: Request, deptId: Int) async throws -> [SysDeptVO] {
        var query: SQLQueryString = SQLQueryString(stringLiteral: """
            SELECT dept_id AS deptId, IFNULL(parent_dept_id, 0) AS parentId, dept_name AS deptName,
                   order_num AS orderNum, status
            FROM sys_dept WHERE del_flag = '0' AND CONCAT('.', mpath) NOT LIKE '%.\(deptId).%'
            """)
        query += SqlUtil.tenantAnd("sys_dept", req.currentTenantId)
        query += " ORDER BY order_num ASC"
        return try await req.sql.raw(query).all(decoding: SysDeptVO.self)
    }

    // ===== 部门树（treeselect） =====
    static func treeselect(_ req: Request) async throws -> [TreeNode] {
        var query: SQLQueryString = "SELECT dept_id AS id, dept_name AS label, IFNULL(parent_dept_id, 0) AS parentId, order_num AS orderNum FROM sys_dept WHERE del_flag = '0'"
        query += SqlUtil.tenantAnd("sys_dept", req.currentTenantId)
        let rows = try await req.sql.raw(query).all(decoding: FlatTreeRow.self)
        return TreeUtil.build(rows)
    }

    // ===== 部门树（按数据权限，INNER JOIN 创建者 + dataScope 片段） =====
    static func treeselectByOrg(_ req: Request, dataScopeSql: String) async throws -> [TreeNode] {
        var query: SQLQueryString = """
            SELECT dept.dept_id AS id, dept.dept_name AS label, IFNULL(dept.parent_dept_id, 0) AS parentId, dept.order_num AS orderNum
            FROM sys_dept dept
            INNER JOIN sys_user `user` ON dept.create_by = `user`.user_name
            WHERE dept.del_flag = '0'
            """
        query += SqlUtil.tenantAnd("dept", req.currentTenantId)
        if !dataScopeSql.isEmpty { query += SQLQueryString(stringLiteral: " AND \(dataScopeSql)") }
        query += " ORDER BY dept.order_num ASC"
        let rows = try await req.sql.raw(query).all(decoding: FlatTreeRow.self)
        return TreeUtil.build(rows)
    }

    // ===== 角色已选部门 id（roleDeptTreeselect 的 checkedKeys） =====
    static func checkedKeys(_ req: Request, roleId: Int) async throws -> [Int] {
        var query: SQLQueryString = """
            SELECT dept.dept_id AS id FROM sys_dept dept
            INNER JOIN sys_role_dept rd ON rd.dept_id = dept.dept_id
            INNER JOIN sys_role role ON role.role_id = rd.role_id AND role.del_flag = '0'
            WHERE rd.role_id = \(bind: roleId) AND dept.del_flag = '0'
            """
        query += SqlUtil.tenantAnd("dept", req.currentTenantId)
        return try await req.sql.raw(query).all().compactMap { try? $0.decode(column: "id", as: Int.self) }
    }

    // ===== 新增/编辑（维护 mpath） =====
    static func addOrUpdate(_ req: Request, _ dto: ReqAddSysDept, operatorName: String) async throws {
        let sql = req.sql
        let tenantId = req.currentTenantId
        var parentMpath = ""
        if let parentId = dto.parentId, parentId != 0 {
            guard let parent = try await deptRow(sql, deptId: parentId, tenantId: tenantId) else { throw apiError("父部门不存在") }
            parentMpath = parent.mpath
        }
        let now = utcNowString()

        if let deptId = dto.deptId {
            guard let exist = try await deptRow(sql, deptId: deptId, tenantId: tenantId) else { throw apiError("部门不存在或不属于当前租户") }
            if let parentId = dto.parentId, parentId != 0, ("." + parentMpath).contains(".\(deptId).") {
                throw apiError("不能将部门挂载到自身或其子部门下")
            }
            var update: SQLQueryString = "UPDATE sys_dept SET dept_name = \(bind: dto.deptName), order_num = \(bind: dto.orderNum), status = \(bind: dto.status), update_by = \(bind: operatorName), update_time = \(bind: now), parent_dept_id = \(bind: dto.parentId == 0 ? nil : dto.parentId)"
            update += ", leader = \(bind: dto.leader)"
            update += ", phone = \(bind: dto.phone)"
            update += ", email = \(bind: dto.email)"
            if let remark = dto.remark { update += ", remark = \(bind: remark)" }
            update += " WHERE dept_id = \(bind: deptId)"
            update += SqlUtil.tenantAnd("sys_dept", tenantId)
            _ = try await sql.raw(update).all()
            let newMpath = parentMpath + "\(deptId)."
            if exist.mpath != newMpath {
                _ = try await sql.raw("UPDATE sys_dept SET mpath = \(bind: newMpath) WHERE dept_id = \(bind: deptId)").all()
                if !exist.mpath.isEmpty {
                    _ = try await sql.raw("UPDATE sys_dept SET mpath = REPLACE(mpath, \(bind: exist.mpath), \(bind: newMpath)) WHERE mpath LIKE \(bind: exist.mpath + "%") AND dept_id != \(bind: deptId)").all()
                }
            }
        } else {
            let tid = tenantId ?? 0
            var insert: SQLQueryString = """
                INSERT INTO sys_dept (dept_name, order_num, leader, phone, email, status, del_flag, parent_dept_id, mpath,
                       remark, create_by, update_by, create_time, update_time, tenant_id)
                VALUES (\(bind: dto.deptName), \(bind: dto.orderNum), \(bind: dto.leader), \(bind: dto.phone),
                        \(bind: dto.email), \(bind: dto.status), '0', \(bind: dto.parentId == 0 ? nil : dto.parentId), '',
                        \(bind: dto.remark ?? ""), \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now), \(bind: tid))
                """
            _ = try await sql.raw(insert).all()
            let deptId = try await lastInsertId(sql)
            let newMpath = parentMpath + "\(deptId)."
            _ = try await sql.raw("UPDATE sys_dept SET mpath = \(bind: newMpath) WHERE dept_id = \(bind: deptId)").all()
        }
    }

    // ===== 删除（有子部门则拒绝，软删） =====
    static func delete(_ req: Request, deptId: Int, operatorName: String) async throws {
        let sql = req.sql
        let tenantId = req.currentTenantId
        var childQuery: SQLQueryString = "SELECT COUNT(*) AS cnt FROM sys_dept WHERE del_flag = '0' AND parent_dept_id = \(bind: deptId)"
        childQuery += SqlUtil.tenantAnd("sys_dept", tenantId)
        let childCount = try await sql.raw(childQuery).first()?.decode(column: "cnt", as: Int.self) ?? 0
        if childCount > 0 { throw apiError("该部门下还存在其他部门，无法删除") }
        let now = utcNowString()
        var update: SQLQueryString = "UPDATE sys_dept SET del_flag = '2', update_by = \(bind: operatorName), update_time = \(bind: now) WHERE dept_id = \(bind: deptId)"
        update += SqlUtil.tenantAnd("sys_dept", tenantId)
        _ = try await sql.raw(update).all()
    }

    // ===== 私有辅助 =====

    private static func deptRow(_ sql: SQLDatabase, deptId: Int, tenantId: Int?) async throws -> DeptMpathRow? {
        var query: SQLQueryString = "SELECT dept_id AS deptId, mpath FROM sys_dept WHERE dept_id = \(bind: deptId) AND del_flag = '0'"
        query += SqlUtil.tenantAnd("sys_dept", tenantId)
        query += " LIMIT 1"
        return try await sql.raw(query).first(decoding: DeptMpathRow.self)
    }
}

struct DeptMpathRow: Codable {
    var deptId: Int
    var mpath: String
}
