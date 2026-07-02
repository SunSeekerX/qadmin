package com.qadmin.modules.system.menu

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.qadmin.common.ApiException
import com.qadmin.modules.system.RelationMapper
import com.qadmin.modules.system.role.RoleMapper
import com.qadmin.shared.RedisKeys
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.jdbc.core.JdbcTemplate
import org.springframework.stereotype.Service
import org.springframework.transaction.annotation.Transactional

// 菜单管理 service（语义对齐 NestJS menu.service.ts / Go menu_service.go）。
// 树形结构用 mpath 物化路径维护：每条 mpath = 父mpath + 自身id + '.'。
// 物理删除（menu 表无 del_flag）。改 perms/status/mpath 时清相关用户权限缓存。
// 跨表 SQL（mpath REPLACE 级联、受影响用户 id）走 JdbcTemplate；单表 CRUD 走 BaseMapper。
@Service
class MenuService(
    private val menuMapper: MenuMapper,
    private val roleMapper: RoleMapper,
    private val relationMapper: RelationMapper,
    private val redis: StringRedisTemplate,
    private val jdbc: JdbcTemplate,
) {

    // ========== 列表 ==========

    // 菜单列表：扁平，输出含 parentId=ifnull(parent_menu_id,0)（对齐 NestJS list）
    fun list(menuName: String?, status: String?): List<Map<String, Any?>> {
        val wrapper = QueryWrapper<MenuEntity>()
        if (!menuName.isNullOrBlank()) wrapper.like("menu_name", menuName)
        if (!status.isNullOrBlank()) wrapper.eq("status", status)
        wrapper.orderByAsc("order_num", "create_time")
        return menuMapper.selectList(wrapper).map { toListVO(it) }
    }

    // 详情：按 id 查（对齐 NestJS findRawById）
    fun getById(menuId: Int): Map<String, Any?>? {
        val menu = menuMapper.selectById(menuId) ?: return null
        return toDetailVO(menu)
    }

    // 排除自身及子树（编辑上级菜单下拉用）：mpath not like '%.id.%'（对齐 NestJS outList）
    fun listExclude(menuId: Int): List<Map<String, Any?>> {
        val wrapper = QueryWrapper<MenuEntity>()
        wrapper.apply("concat('.', mpath) not like {0}", "%.$menuId.%")
        wrapper.orderByAsc("parent_menu_id", "order_num")
        return menuMapper.selectList(wrapper).map { toListVO(it) }
    }

    // ========== 树 ==========

    // 菜单树下拉：{id,label,children}（对齐 NestJS treeselect + handleTree）
    fun treeselect(): List<TreeNode> {
        val wrapper = QueryWrapper<MenuEntity>()
        wrapper.orderByAsc("order_num")
        val menus = menuMapper.selectList(wrapper)
        val nodes = menus.map { TreeNode(it.menuId!!, it.menuName ?: "", it.parentMenuId ?: 0) }
        return buildTree(nodes, 0)
    }

    // 角色菜单树：菜单树 + 该角色已勾选 menuId（对齐 NestJS getCheckedKeys 返回结构）
    fun roleMenuTreeselect(roleId: Int): Map<String, Any?> {
        val menus = treeselect()
        var checkedKeys = relationMapper.selectMenuIdsByRole(roleId)
        // 父子联动严格(menuCheckStrictly=1)时只保留叶子节点 id（去掉有子节点的父 id）
        val role = roleMapper.selectById(roleId)
        if (role?.menuCheckStrictly == 1) {
            val parentIds = collectParentIds(menus)
            checkedKeys = checkedKeys.filter { it !in parentIds }
        }
        return mapOf("menus" to menus, "checkedKeys" to checkedKeys)
    }

    // ========== 增删改 ==========

    // 新增菜单：前端 parentId → 实体 parentMenuId；维护 mpath（父mpath + 新id + '.'）
    @Transactional
    fun create(menu: MenuEntity, parentId: Int?) {
        var parentMpath = ""
        if (parentId != null && parentId > 0) {
            val parent = menuMapper.selectById(parentId) ?: throw ApiException("父菜单不存在", 500)
            parentMpath = parent.mpath ?: ""
            menu.parentMenuId = parentId
        } else {
            menu.parentMenuId = null
        }
        menu.menuId = null
        menuMapper.insert(menu)
        val newId = menu.menuId!!
        val newMpath = parentMpath + newId + "."
        val patch = MenuEntity().apply { menuId = newId; mpath = newMpath }
        menuMapper.updateById(patch)
    }

    // 编辑菜单：mpath 级联更新子树 + 权限缓存失效（对齐 Go UpdateMenu）
    @Transactional
    fun update(menu: MenuEntity, parentId: Int?) {
        val menuId = menu.menuId ?: throw ApiException("菜单ID不能为空", 500)
        val existing = menuMapper.selectById(menuId) ?: throw ApiException("菜单不存在", 500)
        val oldMpath = existing.mpath ?: ""
        val oldPerms = existing.perms
        val oldStatus = existing.status

        var parentMpath = ""
        if (parentId != null && parentId > 0) {
            val parent = menuMapper.selectById(parentId) ?: throw ApiException("父菜单不存在", 500)
            parentMpath = parent.mpath ?: ""
            if (("." + parentMpath).contains(".$menuId.")) {
                throw ApiException("不能将菜单挂载到自身或其子菜单下", 500)
            }
            menu.parentMenuId = parentId
        } else {
            menu.parentMenuId = null
        }

        menuMapper.updateById(menu)

        val newMpath = parentMpath + menuId + "."
        if (oldMpath != newMpath) {
            val patch = MenuEntity().apply { this.menuId = menuId; mpath = newMpath }
            menuMapper.updateById(patch)
            // 级联更新子树 mpath 前缀（自身已单独改过，排除）
            if (oldMpath.isNotEmpty()) {
                jdbc.update(
                    "UPDATE sys_menu SET mpath = REPLACE(mpath, ?, ?) WHERE mpath LIKE ? AND menu_id != ?",
                    oldMpath, newMpath, "$oldMpath%", menuId,
                )
            }
        }

        val mpathChanged = oldMpath.isNotEmpty() && oldMpath != newMpath
        if (oldPerms != menu.perms || oldStatus != menu.status || mpathChanged) {
            val affected = if (oldStatus != menu.status || mpathChanged)
                affectedUserIdsBySubtree(menuId)
            else
                affectedUserIdsByMenu(menuId)
            clearPermissionCache(affected)
        }
    }

    // 删除菜单：有子菜单禁止删除 → 解绑 sys_role_menu → 物理删（对齐 NestJS delete + Go DeleteMenu）
    @Transactional
    fun delete(menuId: Int) {
        val childCount = menuMapper.selectCount(QueryWrapper<MenuEntity>().eq("parent_menu_id", menuId))
        if (childCount > 0) throw ApiException("该菜单下还存在其他菜单，无法删除", 500)
        val affected = affectedUserIdsByMenu(menuId)
        relationMapper.deleteRoleMenusByMenu(menuId)
        menuMapper.deleteById(menuId)
        clearPermissionCache(affected)
    }

    // ========== 私有：受影响用户 / VO / 树 / 缓存 ==========

    // 直接关联此菜单的用户（sys_role_menu -> sys_user_role）
    private fun affectedUserIdsByMenu(menuId: Int): List<Int> = jdbc.query(
        "SELECT DISTINCT ur.user_id FROM sys_user_role ur " +
            "INNER JOIN sys_role_menu rm ON rm.role_id = ur.role_id WHERE rm.menu_id = ?",
        { rs, _ -> rs.getInt(1) },
        menuId,
    )

    // 菜单子树关联的所有用户（mpath 匹配整棵子树）
    private fun affectedUserIdsBySubtree(menuId: Int): List<Int> = jdbc.query(
        "SELECT DISTINCT ur.user_id FROM sys_user_role ur " +
            "INNER JOIN sys_role_menu rm ON rm.role_id = ur.role_id " +
            "INNER JOIN sys_menu m ON m.menu_id = rm.menu_id " +
            "WHERE concat('.', m.mpath) LIKE concat('%.', ?, '.%')",
        { rs, _ -> rs.getInt(1) },
        menuId,
    )

    // 列表 VO（对齐 NestJS list select：含 menuId/menuName/parentId/orderNum/perms/icon/component/menuType/status/createTime）
    private fun toListVO(m: MenuEntity): Map<String, Any?> = linkedMapOf(
        "menuId" to m.menuId,
        "menuName" to m.menuName,
        "parentId" to (m.parentMenuId ?: 0),
        "orderNum" to m.orderNum,
        "status" to m.status,
        "perms" to m.perms,
        "icon" to m.icon,
        "component" to m.component,
        "menuType" to m.menuType,
        "createTime" to m.createTime,
    )

    // 详情 VO（对齐 NestJS findRawById：额外含 path/query/isFrame/isCache/visible）
    private fun toDetailVO(m: MenuEntity): Map<String, Any?> = linkedMapOf(
        "menuId" to m.menuId,
        "menuName" to m.menuName,
        "parentId" to (m.parentMenuId ?: 0),
        "orderNum" to m.orderNum,
        "status" to m.status,
        "perms" to m.perms,
        "icon" to m.icon,
        "component" to m.component,
        "menuType" to m.menuType,
        "isFrame" to m.isFrame,
        "isCache" to m.isCache,
        "visible" to m.visible,
        "path" to m.path,
        "query" to m.query,
        "createTime" to m.createTime,
    )

    // 扁平节点构树（对齐 handleTree：parent 不在集合内即为根）
    private fun buildTree(nodes: List<TreeNode>, rootParentId: Int): List<TreeNode> {
        val childMap = HashMap<Int, MutableList<TreeNode>>()
        for (n in nodes) childMap.getOrPut(n.parentId) { mutableListOf() }.add(n)
        fun build(parentId: Int): List<TreeNode> {
            val children = childMap[parentId] ?: return emptyList()
            for (c in children) {
                val sub = build(c.id)
                if (sub.isNotEmpty()) c.children = sub
            }
            return children
        }
        return build(rootParentId)
    }

    // 收集所有有子节点的节点 id（菜单严格联动时过滤父 id 用）
    private fun collectParentIds(nodes: List<TreeNode>): Set<Int> {
        val result = HashSet<Int>()
        fun walk(list: List<TreeNode>) {
            for (n in list) {
                val children = n.children
                if (!children.isNullOrEmpty()) {
                    result.add(n.id)
                    walk(children)
                }
            }
        }
        walk(nodes)
        return result
    }

    // 清相关用户的权限/角色 Redis 缓存（菜单变更影响鉴权时）
    private fun clearPermissionCache(userIds: List<Int>) {
        if (userIds.isEmpty()) return
        val keys = userIds.flatMap {
            listOf(RedisKeys.adminPermissions(it), RedisKeys.adminRoleKeys(it), RedisKeys.adminRoles(it))
        }
        redis.delete(keys)
    }
}

// 前端 tree 组件节点：{id,label,parentId,children}
class TreeNode(
    val id: Int,
    val label: String,
    val parentId: Int,
    var children: List<TreeNode>? = null,
)
