import SQLKit
import Vapor

// 菜单查询服务。raw SQL，显式列别名。对齐 NestJS getAllPermissionsByRoles / getMenuList。
enum MenuService {
    // 把 [Int] 拼成绑定的 IN 列表片段：`\(bind:),\(bind:),...`
    private static func inList(_ ids: [Int]) -> SQLQueryString {
        var frag: SQLQueryString = ""
        for (i, id) in ids.enumerated() {
            frag += i == 0 ? "\(bind: id)" : ", \(bind: id)"
        }
        return frag
    }

    // 角色数组 → 去重权限标识（对齐 NestJS getAllPermissionsByRoles）
    static func permissionsByRoles(_ sql: SQLDatabase, roleIds: [Int]) async throws -> [String] {
        if roleIds.isEmpty { return [] }
        let query: SQLQueryString = """
            SELECT DISTINCT m.perms AS perms
            FROM sys_menu m
            INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
            INNER JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag = '0'
            WHERE m.perms IS NOT NULL AND m.perms != '' AND r.status = '0'
              AND r.role_id IN (\(inList(roleIds)))
            """
        let rows = try await sql.raw(query).all()
        var perms: [String] = []
        for row in rows {
            if let p = try? row.decode(column: "perms", as: String.self) { perms.append(p) }
        }
        return Array(Set(perms))
    }

    // 当前用户可见菜单（menu_type in ('M','C') 且 status='0'）。
    // 对齐 NestJS getMenuList：admin 取全部，非 admin 关联角色。返回扁平行供 RouterBuilder 构树。
    static func menusForUser(_ sql: SQLDatabase, isAdmin: Bool, roleIds: [Int]) async throws -> [SysMenuRow] {
        if isAdmin {
            let query: SQLQueryString = """
                SELECT m.menu_id AS menuId, IFNULL(m.parent_menu_id, 0) AS parentId, m.menu_name AS menuName,
                       m.order_num AS orderNum, m.path, m.component, m.query, m.visible, m.status,
                       m.perms, m.icon, m.menu_type AS menuType, m.is_frame AS isFrame, m.is_cache AS isCache, m.mpath
                FROM sys_menu m
                WHERE m.menu_type IN ('M','C') AND m.status = '0' ORDER BY m.order_num
                """
            return try await sql.raw(query).all(decoding: SysMenuRow.self)
        }
        if roleIds.isEmpty { return [] }
        let query: SQLQueryString = """
            SELECT m.menu_id AS menuId, IFNULL(m.parent_menu_id, 0) AS parentId, m.menu_name AS menuName,
                   m.order_num AS orderNum, m.path, m.component, m.query, m.visible, m.status,
                   m.perms, m.icon, m.menu_type AS menuType, m.is_frame AS isFrame, m.is_cache AS isCache, m.mpath
            FROM sys_menu m
            INNER JOIN sys_role_menu rm ON rm.menu_id = m.menu_id
            INNER JOIN sys_role r ON r.role_id = rm.role_id AND r.del_flag = '0'
            WHERE m.menu_type IN ('M','C') AND m.status = '0' AND r.status = '0'
              AND r.role_id IN (\(inList(roleIds)))
            GROUP BY m.menu_id ORDER BY m.order_num
            """
        return try await sql.raw(query).all(decoding: SysMenuRow.self)
    }
}
