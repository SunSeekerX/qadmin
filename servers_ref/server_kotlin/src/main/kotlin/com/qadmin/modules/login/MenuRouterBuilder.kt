package com.qadmin.modules.login

import com.qadmin.modules.system.menu.MenuEntity

// 前端路由树构建（对齐 Go menu_service createRouterTree / NestJS getMenuList + createRouterTree）。
// parentId = parentMenuId ?: 0；顶层 C 类菜单包一层 Layout 壳；M 类目录补 Layout/ParentView。
object MenuRouterBuilder {

    private class Node(val menu: MenuEntity, val children: MutableList<Node> = mutableListOf())

    // 入口：扁平菜单 → 前端路由 VO 列表
    fun build(menus: List<MenuEntity>): List<Map<String, Any?>> {
        val tree = buildTree(menus, 0)

        // 顶层处理：路径补绝对前缀；顶层 C 类菜单包 Layout 壳
        val topLevel = mutableListOf<Node>()
        for (node in tree) {
            val rawPath = node.menu.path ?: ""
            val absolutePath = if (rawPath.startsWith("/")) rawPath else "/$rawPath"
            node.menu.path = absolutePath
            if (node.menu.menuType == "C") {
                val wrapper = Node(
                    MenuEntity().apply {
                        component = "Layout"
                        visible = "0"
                        path = "/"
                        isFrame = 1
                        menuType = ""
                    },
                    mutableListOf(node),
                )
                topLevel.add(wrapper)
            } else {
                topLevel.add(node)
            }
        }

        return createRouterTree(topLevel)
    }

    // 扁平列表 → 树（parentId 索引）
    private fun buildTree(menus: List<MenuEntity>, rootParentId: Int): List<Node> {
        val childMap = HashMap<Int, MutableList<Node>>()
        for (m in menus) {
            val parentId = m.parentMenuId ?: 0
            childMap.getOrPut(parentId) { mutableListOf() }.add(Node(m))
        }
        fun attach(parentId: Int): List<Node> {
            val children = childMap[parentId] ?: return emptyList()
            for (c in children) {
                c.children.addAll(attach(c.menu.menuId ?: -1))
            }
            return children
        }
        return attach(rootParentId)
    }

    // 节点树 → 前端路由 VO
    private fun createRouterTree(nodes: List<Node>): List<Map<String, Any?>> {
        val result = mutableListOf<Map<String, Any?>>()
        for (node in nodes) {
            val menu = node.menu
            val path = menu.path ?: ""
            val router = linkedMapOf<String, Any?>()
            router["hidden"] = menu.visible == "1"
            router["path"] = path

            val name = firstToUpper(path)
            if (name.isNotEmpty()) router["name"] = name

            if (menu.menuType == "M" && menu.isFrame == 1) router["redirect"] = "noRedirect"

            if (menu.menuType == "M") {
                router["alwaysShow"] = true
                router["component"] = if (path.contains("/")) "Layout" else "ParentView"
            } else {
                router["component"] = menu.component
            }

            val meta = linkedMapOf<String, Any?>(
                "title" to menu.menuName,
                "icon" to menu.icon,
                "noCache" to (menu.isCache != "0"),
                "link" to if (menu.isFrame == 0) menu.component else null,
            )
            router["meta"] = meta

            if (node.children.isNotEmpty()) router["children"] = createRouterTree(node.children)

            result.add(router)
        }
        return result
    }

    // 去掉首个 /，trim，全小写，首字母大写（对齐 NestJS firstToUpper）
    private fun firstToUpper(pathStr: String): String {
        var s = pathStr.replaceFirst("/", "").trim()
        if (s.isEmpty()) return ""
        s = s.lowercase()
        return s[0].uppercaseChar() + s.substring(1)
    }
}
