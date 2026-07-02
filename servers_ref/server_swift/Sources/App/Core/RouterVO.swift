import Vapor

// 前端路由元信息
struct RouterMeta: Content {
    var title: String
    var icon: String
    var noCache: Bool
    var link: String?
}

// 前端路由节点 —— 字段对齐 NestJS SysRouter / C# RouterVo
struct RouterVO: Content {
    var name: String?
    var path: String
    var hidden: Bool
    var redirect: String?
    var component: String?
    var alwaysShow: Bool?
    var query: String?
    var meta: RouterMeta
    var children: [RouterVO]?
}

// 扁平菜单 → 前端路由树。纯函数，复刻 NestJS getMenuList + createRouterTree（C# RouterBuilder 同构）。
enum RouterBuilder {
    static func build(_ menus: [SysMenuRow]) -> [RouterVO] {
        var byParent: [Int: [SysMenuRow]] = [:]
        for menu in menus {
            byParent[menu.parentId, default: []].append(menu)
        }
        for key in byParent.keys {
            byParent[key]?.sort { $0.orderNum < $1.orderNum }
        }
        let roots = byParent[0] ?? []

        var result: [RouterVO] = []
        for node in roots {
            if node.menuType == "C" {
                // 顶级 C：包一层 Layout 壳，真实页面作为唯一子节点（保留原始相对路径）
                let child = createRouter(node, byParent: byParent, effPath: node.path)
                result.append(RouterVO(
                    name: nil, path: "/", hidden: false, redirect: nil,
                    component: "Layout", alwaysShow: nil, query: nil,
                    meta: RouterMeta(title: "", icon: "", noCache: true, link: nil),
                    children: [child]
                ))
            } else {
                // 顶级 M：path 先变 '/'+path 再过 createRouter
                result.append(createRouter(node, byParent: byParent, effPath: "/" + node.path))
            }
        }
        return result
    }

    private static func createRouter(_ node: SysMenuRow, byParent: [Int: [SysMenuRow]], effPath: String) -> RouterVO {
        var vo = RouterVO(
            name: firstToUpper(effPath),
            path: effPath,
            hidden: node.visible != "0",   // visible=='0'?false:true
            redirect: nil,
            component: nil,
            alwaysShow: nil,
            query: nil,
            meta: RouterMeta(
                title: node.menuName,
                icon: node.icon,
                noCache: node.isCache != "0", // isCache==0?false:true
                link: node.isFrame == 0 ? node.component : nil
            ),
            children: nil
        )

        if node.menuType == "M" && node.isFrame == 1 { vo.redirect = "noRedirect" }
        if node.menuType == "M" {
            vo.component = effPath.contains("/") ? "Layout" : "ParentView"
            vo.alwaysShow = true
        } else {
            vo.component = node.component
        }

        if let children = byParent[node.menuId], !children.isEmpty {
            vo.children = children.map { createRouter($0, byParent: byParent, effPath: $0.path) }
        }
        return vo
    }

    // 复刻 NestJS firstToUpper：只去掉首个 '/'，trim；空→nil（不设 name）；否则整体小写后首字母大写
    private static func firstToUpper(_ pathStr: String) -> String? {
        var str = pathStr
        if let idx = str.firstIndex(of: "/") { str.remove(at: idx) }
        str = str.trimmingCharacters(in: .whitespaces)
        if str.isEmpty { return nil }
        let lower = str.lowercased()
        return lower.prefix(1).uppercased() + lower.dropFirst()
    }
}
