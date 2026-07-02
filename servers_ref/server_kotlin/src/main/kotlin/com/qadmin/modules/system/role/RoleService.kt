package com.qadmin.modules.system.role

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import com.qadmin.common.TimeUtil
import com.qadmin.common.UserContext
import com.qadmin.modules.system.RelationMapper
import com.qadmin.modules.system.dept.DeptEntity
import com.qadmin.modules.system.dept.DeptMapper
import com.qadmin.modules.system.menu.TreeNode
import com.qadmin.modules.system.tenant.TenantService
import com.qadmin.modules.system.user.UserEntity
import com.qadmin.modules.system.user.UserMapper
import com.qadmin.shared.RedisKeys
import org.springframework.context.annotation.Lazy
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Service
import org.springframework.transaction.annotation.Transactional

// 角色管理 service（语义对齐 NestJS role.service.ts / Go role_service.go）。
// 软删 del_flag（deleteById 即软删，MP 全局逻辑删除已配）；多对多关联走 RelationMapper（程序关联，无外键）。
// 角色变更（更新/删除/状态停用/授权变更）后清相关用户的权限/角色 Redis 缓存以踢下线重算。
@Service
class RoleService(
    private val roleMapper: RoleMapper,
    private val relationMapper: RelationMapper,
    private val deptMapper: DeptMapper,
    private val userMapper: UserMapper,
    private val redis: StringRedisTemplate,
    @Lazy private val tenantService: TenantService,
) {

    // ========== 列表 / 详情 ==========

    // 分页查询（roleSort、createTime 升序，对齐 NestJS order）。返回精简 VO（对齐 NestJS select 字段）。
    fun list(dto: RoleListDto): Pair<List<Map<String, Any?>>, Long> {
        val page: Page<RoleEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) {
            page.addOrder(com.baomidou.mybatisplus.core.metadata.OrderItem.asc("role_sort"))
            page.addOrder(com.baomidou.mybatisplus.core.metadata.OrderItem.asc("create_time"))
        }
        val result = roleMapper.selectPage(page, buildWrapper(dto))
        return result.records.map { toListVO(it) } to result.total
    }

    // 导出用全量查询（最多 10000 条，对齐 Go Export）
    fun listForExport(dto: RoleListDto): List<RoleEntity> {
        val wrapper = buildWrapper(dto)
        wrapper.orderByAsc("role_sort", "create_time")
        wrapper.last("limit 10000")
        return roleMapper.selectList(wrapper)
    }

    private fun buildWrapper(dto: RoleListDto): QueryWrapper<RoleEntity> {
        val wrapper = QueryWrapper<RoleEntity>()
        if (!dto.roleName.isNullOrBlank()) wrapper.like("role_name", dto.roleName)
        if (!dto.roleKey.isNullOrBlank()) wrapper.like("role_key", dto.roleKey)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        if (!dto.beginTime.isNullOrBlank()) wrapper.ge("create_time", TimeUtil.bizDayStartUtc(dto.beginTime!!))
        if (!dto.endTime.isNullOrBlank()) wrapper.lt("create_time", TimeUtil.bizNextDayStartUtc(dto.endTime!!))
        return wrapper
    }

    // 详情（返回完整实体，前端编辑回填用）
    fun findById(roleId: Int): RoleEntity? = roleMapper.selectById(roleId)

    // ========== 增删改 ==========

    // 新增角色：写角色 + 写 sys_role_menu 关联（带 menuIds 时）
    @Transactional
    fun create(role: RoleEntity, menuIds: List<Int>?) {
        assertMenusInTenantPackage(menuIds)
        // 校验 roleKey 在当前租户内唯一（仅比对未删除行，租户条件由 TenantLineHandler 自动追加），重复则拒绝，防权限字符歧义
        val dupCount = roleMapper.selectCount(QueryWrapper<RoleEntity>().eq("role_key", role.roleKey).eq("del_flag", "0"))
        if (dupCount > 0) throw ApiException("角色权限字符已存在，请更换")
        role.roleId = null
        role.delFlag = "0"
        role.tenantId = role.tenantId ?: 0
        roleMapper.insert(role)
        val newId = role.roleId!!
        if (!menuIds.isNullOrEmpty()) {
            relationMapper.insertRoleMenus(newId, menuIds)
        }
    }

    // 编辑角色：更新角色 + 重写 sys_role_menu（带 menuIds 时先删后插）→ 清缓存
    @Transactional
    fun update(role: RoleEntity, menuIds: List<Int>?) {
        val roleId = role.roleId ?: throw ApiException("角色ID不能为空")
        val exist = roleMapper.selectById(roleId) ?: throw ApiException("角色不存在")
        assertNotSuperAdminRole(exist)
        assertMenusInTenantPackage(menuIds)
        // 校验 roleKey 在当前租户内唯一（仅比对未删除行，排除自身 roleId，租户条件由 TenantLineHandler 自动追加），重复则拒绝，防权限字符歧义。
        // roleKey 空值已由 DTO @NotBlank 在入口挡为 400，这里无条件查重，杜绝空串短路绕过去重
        val dupCount = roleMapper.selectCount(QueryWrapper<RoleEntity>().eq("role_key", role.roleKey).eq("del_flag", "0").ne("role_id", roleId))
        if (dupCount > 0) throw ApiException("角色权限字符已存在，请更换")
        role.tenantId = exist.tenantId
        roleMapper.updateById(role)
        if (menuIds != null) {
            relationMapper.deleteRoleMenus(roleId)
            if (menuIds.isNotEmpty()) relationMapper.insertRoleMenus(roleId, menuIds)
        }
        clearAffectedUsers(roleId)
    }

    // 批量删除（软删）：清 sys_role_menu/sys_role_dept/sys_user_role 关联 → deleteById 软删 → 清缓存
    @Transactional
    fun delete(roleIds: List<Int>) {
        if (roleIds.isEmpty()) return
        for (roleId in roleIds) assertNotSuperAdminRoleId(roleId)
        for (roleId in roleIds) {
            relationMapper.deleteRoleMenus(roleId)
            relationMapper.deleteRoleDepts(roleId)
            val userIds = relationMapper.selectUserIdsByRole(roleId)
            if (userIds.isNotEmpty()) relationMapper.deleteRoleUsers(roleId, userIds)
            roleMapper.deleteById(roleId)
            clearUserCache(userIds)
        }
    }

    // 更新数据权限：保存 dataScope + 重写 sys_role_dept（deptCheckStrictly 时只取叶子）→ 清缓存
    @Transactional
    fun updateDataScope(roleId: Int, dataScope: String?, deptIds: List<Int>?, deptCheckStrictly: Boolean) {
        val exist = roleMapper.selectById(roleId) ?: throw ApiException("角色不存在")
        assertNotSuperAdminRole(exist)
        // 跨租户校验：所有 deptId 必须属于当前租户，防把他租户部门塞进数据权限（对齐 NestJS deptService.listByIdArr 数量比对）
        if (!deptIds.isNullOrEmpty()) {
            val owned = deptMapper.selectByIds(deptIds)
            if (owned.size != deptIds.size) throw ApiException("存在不属于当前租户的部门，操作被拒绝")
        }
        val patch = RoleEntity().apply { this.roleId = roleId; this.dataScope = dataScope }
        roleMapper.updateById(patch)
        relationMapper.deleteRoleDepts(roleId)
        var ids = deptIds ?: emptyList()
        if (deptCheckStrictly && ids.isNotEmpty()) ids = filterLeafDeptIds(ids)
        if (ids.isNotEmpty()) relationMapper.insertRoleDepts(roleId, ids)
        clearAffectedUsers(roleId)
    }

    // 修改角色状态：只更新 status；对齐 NestJS/Go，仅停用('1')时才踢相关用户下线
    fun changeStatus(roleId: Int, status: String) {
        assertNotSuperAdminRoleId(roleId)
        val patch = RoleEntity().apply { this.roleId = roleId; this.status = status }
        roleMapper.updateById(patch)
        if (status == "1") clearAffectedUsers(roleId)
    }

    // ========== authUser：角色的已/未分配用户 ==========

    // 角色下已分配用户（分页 + userName/phonenumber 过滤）
    fun allocatedUserList(roleId: Int, userName: String?, phonenumber: String?, pageNum: Long, pageSize: Long): Pair<List<UserEntity>, Long> {
        val userIds = relationMapper.selectUserIdsByRole(roleId)
        if (userIds.isEmpty()) return emptyList<UserEntity>() to 0L
        val wrapper = QueryWrapper<UserEntity>().`in`("user_id", userIds)
        if (!userName.isNullOrBlank()) wrapper.like("user_name", userName)
        if (!phonenumber.isNullOrBlank()) wrapper.like("phonenumber", phonenumber)
        val page = Page<UserEntity>(pageNum.coerceAtLeast(1), pageSize.coerceIn(1, 1000))
        val result = userMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 角色下未分配用户（分页 + userName/phonenumber 过滤）
    fun unallocatedUserList(roleId: Int, userName: String?, phonenumber: String?, pageNum: Long, pageSize: Long): Pair<List<UserEntity>, Long> {
        val userIds = relationMapper.selectUserIdsByRole(roleId)
        val wrapper = QueryWrapper<UserEntity>()
        if (userIds.isNotEmpty()) wrapper.notIn("user_id", userIds)
        if (!userName.isNullOrBlank()) wrapper.like("user_name", userName)
        if (!phonenumber.isNullOrBlank()) wrapper.like("phonenumber", phonenumber)
        val page = Page<UserEntity>(pageNum.coerceAtLeast(1), pageSize.coerceIn(1, 1000))
        val result = userMapper.selectPage(page, wrapper)
        return result.records to result.total
    }

    // 取消用户角色授权（批量）→ 清这些用户的缓存
    fun cancelAuthUser(roleId: Int, userIds: List<Int>) {
        if (userIds.isEmpty()) return
        assertNotSuperAdminRoleId(roleId)
        assertRoleAndUsersSameTenant(roleId, userIds)
        relationMapper.deleteRoleUsers(roleId, userIds)
        clearUserCache(userIds)
    }

    // 给角色批量分配用户（去重已分配者后插入）→ 清这些用户的缓存
    @Transactional
    fun selectAllAuthUser(roleId: Int, userIds: List<Int>) {
        if (userIds.isEmpty()) return
        assertNotSuperAdminRoleId(roleId)
        assertRoleAndUsersSameTenant(roleId, userIds)
        val existing = relationMapper.selectUserIdsByRole(roleId).toSet()
        val toInsert = userIds.filter { it !in existing }
        if (toInsert.isNotEmpty()) relationMapper.insertRoleUsers(roleId, toInsert)
        clearUserCache(userIds)
    }

    // ========== deptTree/:roleId（role 分组下委托 dept）==========

    // 部门权限树 + 该角色已勾选 deptId（对齐 Go DeptTreeByRoleID 返回 {depts, checkedKeys}）
    fun deptTreeByRole(roleId: Int): Map<String, Any?> {
        val depts = deptMapper.selectList(QueryWrapper<DeptEntity>().orderByAsc("parent_dept_id", "order_num"))
        val nodes = depts.map { TreeNode(it.deptId!!, it.deptName ?: "", it.parentDeptId ?: 0) }
        val tree = buildTree(nodes, 0)
        val checkedKeys = deptMapper.selectCheckedDeptIdsByRole(roleId)
        return mapOf("depts" to tree, "checkedKeys" to checkedKeys)
    }

    // ========== 私有：VO / 树 / 叶子过滤 / 缓存 ==========

    // 列表 VO（对齐 NestJS select：roleId/roleName/roleKey/roleSort/status/createTime/createBy/remark）
    private fun toListVO(r: RoleEntity): Map<String, Any?> = linkedMapOf(
        "roleId" to r.roleId,
        "roleName" to r.roleName,
        "roleKey" to r.roleKey,
        "roleSort" to r.roleSort,
        "status" to r.status,
        "createTime" to r.createTime,
        "createBy" to r.createBy,
        "remark" to r.remark,
    )

    // 扁平节点构树（parent 不在集合内即为根，对齐 handleTree）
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

    // 父子联动严格时只取最深节点：过滤掉"在选中集合内还有后代"的部门 id（对齐 Go ListByIdArrFilter）
    private fun filterLeafDeptIds(deptIds: List<Int>): List<Int> {
        val selected = deptIds.toSet()
        val depts = deptMapper.selectByIds(deptIds)
        val mpathById = depts.associate { it.deptId to (it.mpath ?: "") }
        return deptIds.filter { id ->
            // 选中集合内是否存在以 id 为祖先的其他部门（其 mpath 含 ".id."）
            val hasDescendant = selected.any { other ->
                other != id && ("." + (mpathById[other] ?: "")).contains(".$id.")
            }
            !hasDescendant
        }
    }

    // 超级管理员角色(role_key='admin' / role_id=1)是权限锚点，禁止修改/删除/改数据范围/改成员（对齐 NestJS assertNotSuperAdminRole）
    private fun assertNotSuperAdminRole(role: RoleEntity) {
        if (role.roleKey == "admin" || role.roleId == SUPER_ADMIN_ROLE_ID) {
            throw ApiException("超级管理员角色受保护，不允许该操作")
        }
    }

    // 按 roleId 读出后校验（cancel/selectAll/changeStatus/delete 无现成实体时用）
    private fun assertNotSuperAdminRoleId(roleId: Int) {
        val role = roleMapper.selectById(roleId) ?: return
        assertNotSuperAdminRole(role)
    }

    // 非系统租户建/改角色时，所选菜单必须是本租户套餐菜单子集，防越套餐提权（对齐 NestJS assertMenusInTenantPackage）
    private fun assertMenusInTenantPackage(menuIds: List<Int>?) {
        if (menuIds.isNullOrEmpty()) return
        val user = UserContext.get() ?: return
        val tenantId = user.tenantId
        if (tenantId == 0) return // 系统租户不受套餐限制
        val allowed = tenantService.getTenantAllowedMenuIds(tenantId) ?: return
        val allowedSet = allowed.toSet()
        val invalid = menuIds.filter { it !in allowedSet }
        if (invalid.isNotEmpty()) throw ApiException("所选菜单超出当前租户套餐范围")
    }

    // 角色与待绑定用户必须都属于当前租户（对齐 NestJS assertRoleAndUsersSameTenant）
    // 跨租户角色被拦截器过滤后 selectById 返回 null；用户数对比
    private fun assertRoleAndUsersSameTenant(roleId: Int, userIds: List<Int>) {
        val user = UserContext.get() ?: return
        val tenantId = user.tenantId
        if (tenantId == 0) return // 系统租户不受限
        // 角色归属：selectById 已经被拦截器按当前租户过滤，null 即跨租户
        val role = roleMapper.selectById(roleId)
        if (role == null) throw ApiException("角色不存在或不属于当前租户")
        if (userIds.isEmpty()) return
        val count = userMapper.selectCount(QueryWrapper<UserEntity>().`in`("user_id", userIds))
        if (count != userIds.size.toLong()) throw ApiException("存在不属于当前租户的用户，操作被拒绝")
    }

    // 清角色下所有用户的权限/角色缓存（角色变更踢下线重算）
    private fun clearAffectedUsers(roleId: Int) {
        clearUserCache(relationMapper.selectUserIdsByRole(roleId))
    }

    // 清指定用户的权限/角色 Redis 缓存
    private fun clearUserCache(userIds: List<Int>) {
        if (userIds.isEmpty()) return
        val keys = userIds.flatMap {
            listOf(RedisKeys.adminPermissions(it), RedisKeys.adminRoleKeys(it), RedisKeys.adminRoles(it))
        }
        redis.delete(keys)
    }

    companion object {
        private const val SUPER_ADMIN_ROLE_ID = 1
    }
}
