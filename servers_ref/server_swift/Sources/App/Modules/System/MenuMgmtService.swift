import SQLKit
import Vapor

// 菜单管理服务（CRUD + 树 + 角色已选 + 套餐裁剪）。raw SQL，显式列别名。
// 逐字对齐 NestJS sys_menu.service.ts；菜单为全局表（无 tenant_id），故不加租户过滤。
// mpath 物化路径：新增/改父级时维护本节点及子孙前缀；编辑后失效持有该菜单角色下用户登录态。
extension MenuService {
    // ===== 列表（扁平，前端自行建树） =====
    static func list(_ req: Request, _ dto: ReqSysMenuList) async throws -> [SysMenuVO] {
        var whereFrag: SQLQueryString = " WHERE 1=1"
        if let menuName = dto.menuName, !menuName.isEmpty { whereFrag += " AND menu_name LIKE \(bind: "%\(menuName)%")" }
        if let status = dto.status, !status.isEmpty { whereFrag += " AND status = \(bind: status)" }
        var query: SQLQueryString = """
            SELECT menu_id AS menuId, IFNULL(parent_menu_id, 0) AS parentId, menu_name AS menuName,
                   order_num AS orderNum, status, perms, icon, component, menu_type AS menuType, create_time AS createTime
            FROM sys_menu
            """
        query += whereFrag
        query += " ORDER BY order_num ASC, create_time ASC"
        return try await req.sql.raw(query).all(decoding: SysMenuVO.self)
    }

    // ===== 详情（原始字段） =====
    static func findRawById(_ req: Request, menuId: Int) async throws -> SysMenuVO? {
        let query: SQLQueryString = """
            SELECT menu_id AS menuId, IFNULL(parent_menu_id, 0) AS parentId, menu_name AS menuName,
                   order_num AS orderNum, path, component, query, is_frame AS isFrame, is_cache AS isCache,
                   menu_type AS menuType, visible, status, perms, icon, create_time AS createTime
            FROM sys_menu WHERE menu_id = \(bind: menuId) LIMIT 1
            """
        return try await req.sql.raw(query).first(decoding: SysMenuVO.self)
    }

    // ===== 除自身及子孙外的菜单（移动父级选择用） =====
    static func outList(_ req: Request, menuId: Int) async throws -> [SysMenuVO] {
        let query: SQLQueryString = SQLQueryString(stringLiteral: """
            SELECT menu_id AS menuId, IFNULL(parent_menu_id, 0) AS parentId, menu_name AS menuName,
                   order_num AS orderNum, status, perms, icon, component, menu_type AS menuType
            FROM sys_menu WHERE CONCAT('.', mpath) NOT LIKE '%.\(menuId).%' ORDER BY order_num ASC
            """)
        return try await req.sql.raw(query).all(decoding: SysMenuVO.self)
    }

    // ===== 菜单树（treeselect，{id,label,children}），含租户套餐裁剪 =====
    static func treeselect(_ req: Request) async throws -> [TreeNode] {
        let query: SQLQueryString = "SELECT menu_id AS id, menu_name AS label, IFNULL(parent_menu_id, 0) AS parentId, order_num AS orderNum FROM sys_menu ORDER BY order_num ASC"
        let rows = try await req.sql.raw(query).all(decoding: FlatTreeRow.self)
        let tree = TreeUtil.build(rows)
        if let allowed = try await tenantAllowedMenuIds(req) {
            return TreeUtil.prune(tree, allowed: Set(allowed))
        }
        return tree
    }

    // ===== 角色已选菜单 id（roleMenuTreeselect 的 checkedKeys；父子联动则排除父级） =====
    static func checkedKeys(_ req: Request, roleId: Int) async throws -> [Int] {
        let sql = req.sql
        let query: SQLQueryString = """
            SELECT m.menu_id AS menuId, m.mpath AS mpath, r.menu_check_strictly AS menuCheckStrictly
            FROM sys_menu m
            INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
            INNER JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag = '0'
            WHERE rm.role_id = \(bind: roleId)
            """
        let rows = try await sql.raw(query).all(decoding: CheckedKeyRow.self)
        guard let first = rows.first else { return [] }
        // menu_check_strictly=1（关联显示）时排除有后代也被选中的父节点（前端只回显叶子）
        if first.menuCheckStrictly == 1 {
            return rows.filter { menu in
                !rows.contains { sub in
                    sub.menuId != menu.menuId && ("." + sub.mpath).contains(".\(menu.menuId).")
                }
            }.map { $0.menuId }
        }
        return rows.map { $0.menuId }
    }

    // ===== 新增/编辑（维护 mpath + 失效相关用户登录态） =====
    static func addOrUpdate(_ req: Request, _ dto: ReqAddSysMenu, operatorName: String) async throws {
        let sql = req.sql
        var parentMpath = ""
        if let parentId = dto.parentId, parentId != 0 {
            guard let parent = try await menuMpath(sql, menuId: parentId) else { throw apiError("父菜单不存在") }
            parentMpath = parent
        }
        let now = utcNowString()

        if let menuId = dto.menuId {
            // 编辑：禁止挂到自身或子孙下
            let oldMpath = try await menuMpath(sql, menuId: menuId)
            if let parentId = dto.parentId, parentId != 0, ("." + parentMpath).contains(".\(menuId).") {
                throw apiError("不能将菜单挂载到自身或其子菜单下")
            }
            var update: SQLQueryString = "UPDATE sys_menu SET menu_name = \(bind: dto.menuName), order_num = \(bind: dto.orderNum), menu_type = \(bind: dto.menuType), update_by = \(bind: operatorName), update_time = \(bind: now), parent_menu_id = \(bind: dto.parentId == 0 ? nil : dto.parentId)"
            update += ", path = \(bind: dto.path ?? "")"
            update += ", component = \(bind: dto.component)"
            update += ", query = \(bind: dto.query)"
            update += ", is_frame = \(bind: dto.isFrame ?? 1)"
            update += ", is_cache = \(bind: dto.isCache ?? "0")"
            update += ", visible = \(bind: dto.visible ?? "0")"
            update += ", status = \(bind: dto.status ?? "0")"
            update += ", perms = \(bind: dto.perms)"
            update += ", icon = \(bind: dto.icon ?? "#")"
            if let remark = dto.remark { update += ", remark = \(bind: remark)" }
            update += " WHERE menu_id = \(bind: menuId)"
            _ = try await sql.raw(update).all()
            let newMpath = parentMpath + "\(menuId)."
            if oldMpath != newMpath {
                _ = try await sql.raw("UPDATE sys_menu SET mpath = \(bind: newMpath) WHERE menu_id = \(bind: menuId)").all()
                if let oldMpath, !oldMpath.isEmpty {
                    _ = try await sql.raw("UPDATE sys_menu SET mpath = REPLACE(mpath, \(bind: oldMpath), \(bind: newMpath)) WHERE mpath LIKE \(bind: oldMpath + "%") AND menu_id != \(bind: menuId)").all()
                }
            }
            try await RedisService.clearUserSessionCacheBatch(req.application.redis, userIds: try await userIdsByMenuId(sql, menuId: menuId))
        } else {
            // 新增
            var insert: SQLQueryString = """
                INSERT INTO sys_menu (menu_name, order_num, path, component, query, is_frame, is_cache, menu_type,
                       visible, status, perms, icon, parent_menu_id, mpath, remark, create_by, update_by, create_time, update_time)
                VALUES (\(bind: dto.menuName), \(bind: dto.orderNum), \(bind: dto.path ?? ""), \(bind: dto.component),
                        \(bind: dto.query), \(bind: dto.isFrame ?? 1), \(bind: dto.isCache ?? "0"), \(bind: dto.menuType),
                        \(bind: dto.visible ?? "0"), \(bind: dto.status ?? "0"), \(bind: dto.perms), \(bind: dto.icon ?? "#"),
                        \(bind: dto.parentId == 0 ? nil : dto.parentId), '', \(bind: dto.remark ?? ""),
                        \(bind: operatorName), \(bind: operatorName), \(bind: now), \(bind: now))
                """
            _ = try await sql.raw(insert).all()
            let menuId = try await lastInsertId(sql)
            let newMpath = parentMpath + "\(menuId)."
            _ = try await sql.raw("UPDATE sys_menu SET mpath = \(bind: newMpath) WHERE menu_id = \(bind: menuId)").all()
        }
    }

    // ===== 删除（有子菜单则拒绝，解绑角色关联，失效相关用户登录态） =====
    static func delete(_ req: Request, menuId: Int) async throws {
        let sql = req.sql
        let childCount = try await sql.raw("SELECT COUNT(*) AS cnt FROM sys_menu WHERE parent_menu_id = \(bind: menuId)").first()?.decode(column: "cnt", as: Int.self) ?? 0
        if childCount > 0 { throw apiError("该菜单下还存在其他菜单，无法删除") }
        let affected = try await userIdsByMenuId(sql, menuId: menuId)
        _ = try await sql.raw("DELETE FROM sys_role_menu WHERE menu_id = \(bind: menuId)").all()
        _ = try await sql.raw("DELETE FROM sys_menu WHERE menu_id = \(bind: menuId)").all()
        try await RedisService.clearUserSessionCacheBatch(req.application.redis, userIds: affected)
    }

    // ===== 私有辅助 =====

    private static func menuMpath(_ sql: SQLDatabase, menuId: Int) async throws -> String? {
        try await sql.raw("SELECT mpath FROM sys_menu WHERE menu_id = \(bind: menuId) LIMIT 1").first()?.decode(column: "mpath", as: String.self)
    }

    // 持有该菜单（含子树）的角色下所有用户 id（菜单变更失效登录态用）
    private static func userIdsByMenuId(_ sql: SQLDatabase, menuId: Int) async throws -> [Int] {
        let query: SQLQueryString = SQLQueryString(stringLiteral: """
            SELECT DISTINCT ur.user_id AS id FROM sys_menu m
            JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
            JOIN sys_user_role ur ON ur.role_id = rm.role_id
            WHERE m.menu_id = \(menuId) OR CONCAT('.', m.mpath) LIKE '%.\(menuId).%'
            """)
        return try await sql.raw(query).all().compactMap { try? $0.decode(column: "id", as: Int.self) }
    }

    // 当前租户套餐可用菜单 id；系统租户(0)/关闭多租户返回 nil=不限
    private static func tenantAllowedMenuIds(_ req: Request) async throws -> [Int]? {
        guard let tenantId = req.currentTenantId, tenantId != 0 else { return nil }
        let sql = req.sql
        guard let packageId = try await sql.raw("SELECT package_id AS pid FROM sys_tenant WHERE tenant_id = \(bind: tenantId) AND del_flag = '0' LIMIT 1").first()?.decode(column: "pid", as: Int.self) else { return [] }
        guard let json = try await sql.raw("SELECT menu_ids AS menuIds FROM sys_tenant_package WHERE package_id = \(bind: packageId) AND del_flag = '0' LIMIT 1").first()?.decode(column: "menuIds", as: String.self),
              let data = json.data(using: .utf8),
              let allowed = try? JSONDecoder().decode([Int].self, from: data) else { return [] }
        return allowed
    }
}

// 扁平树行（treeselect 用）
struct FlatTreeRow: Codable {
    var id: Int
    var label: String
    var parentId: Int
    var orderNum: Int
}

// checkedKeys 行
struct CheckedKeyRow: Codable {
    var menuId: Int
    var mpath: String
    var menuCheckStrictly: Int?
}

// 程序建树工具（对齐 NestJS SharedService.handleTree）
enum TreeUtil {
    static func build(_ rows: [FlatTreeRow]) -> [TreeNode] {
        var byParent: [Int: [FlatTreeRow]] = [:]
        for row in rows { byParent[row.parentId, default: []].append(row) }
        let ids = Set(rows.map { $0.id })
        // 根 = parentId 不在节点集合中（对齐 handleTree：父不存在即为根）
        let roots = rows.filter { !ids.contains($0.parentId) }
        return roots.map { node(from: $0, byParent: byParent) }
    }

    private static func node(from row: FlatTreeRow, byParent: [Int: [FlatTreeRow]]) -> TreeNode {
        let children = (byParent[row.id] ?? []).map { node(from: $0, byParent: byParent) }
        return TreeNode(id: row.id, label: row.label, children: children.isEmpty ? nil : children)
    }

    // 按允许集裁剪：节点自身在集合内或有保留子节点则保留
    static func prune(_ nodes: [TreeNode], allowed: Set<Int>) -> [TreeNode] {
        var result: [TreeNode] = []
        for node in nodes {
            let children = node.children.map { prune($0, allowed: allowed) } ?? []
            if allowed.contains(node.id) || !children.isEmpty {
                result.append(TreeNode(id: node.id, label: node.label, children: children.isEmpty ? nil : children))
            }
        }
        return result
    }
}
