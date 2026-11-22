package com.qadmin.modules.system.user

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.fasterxml.jackson.databind.ObjectMapper
import com.fasterxml.jackson.module.kotlin.readValue
import com.qadmin.common.ApiException
import com.qadmin.common.Crypto
import com.qadmin.common.TimeUtil
import com.qadmin.common.UserContext
import com.qadmin.modules.system.i18n.BizErrors
import com.qadmin.modules.system.RelationMapper
import com.qadmin.modules.system.config.ConfigMapper
import com.qadmin.modules.system.dept.DeptEntity
import com.qadmin.modules.system.dept.DeptMapper
import com.qadmin.modules.system.post.PostEntity
import com.qadmin.modules.system.post.PostMapper
import com.qadmin.modules.system.role.RoleEntity
import com.qadmin.modules.system.role.RoleMapper
import com.qadmin.modules.system.tenant.TenantMapper
import com.qadmin.modules.system.uipref.SysUiPrefEntity
import com.qadmin.modules.system.uipref.SysUiPrefMapper
import com.qadmin.security.DataScopeContext
import com.qadmin.shared.RedisKeys
import org.slf4j.LoggerFactory
import org.springframework.data.redis.core.ScanOptions
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Service
import org.springframework.transaction.annotation.Transactional

// 用户管理 service（语义对齐当前 Kotlin user 链路）。
// 密码 = bcrypt；改密/改安全字段后清 Redis 会话强制重登。
// 多对多走 RelationMapper（sys_user_role / sys_user_post，程序关联无外键）。
@Service
class UserService(
    private val userMapper: UserMapper,
    private val deptMapper: DeptMapper,
    private val postMapper: PostMapper,
    private val roleMapper: RoleMapper,
    private val relationMapper: RelationMapper,
    private val configMapper: ConfigMapper,
    private val uiPrefMapper: SysUiPrefMapper,
    private val tenantMapper: TenantMapper,
    private val redis: StringRedisTemplate,
    private val mapper: ObjectMapper,
) {
    private val log = LoggerFactory.getLogger(javaClass)

    // 超级管理员账号固定 user_id=1，受保护：禁止停用/改角色/重置密码/删除（对齐 NestJS user.service.ts SUPER_ADMIN_USER_ID）
    private fun assertNotSuperAdminUser(userId: Int) {
        if (userId == SUPER_ADMIN_USER_ID) throw ApiException("超级管理员账号受保护，不允许该操作", 500)
    }

    // 禁止把超级管理员角色(roleId=1)授予/绑定到用户（对齐 NestJS assertNoSuperAdminRole）
    private fun assertNoSuperAdminRole(roleIds: List<Int>?) {
        if (roleIds != null && roleIds.contains(SUPER_ADMIN_ROLE_ID)) {
            throw ApiException("不允许授予超级管理员角色", 500)
        }
    }

    // 跨租户校验：部门/岗位/角色必须都属于当前租户（对齐 NestJS resolveDept/resolvePosts/resolveRoles）。
    // 依赖租户行级拦截器：selectById/selectBatchIds 已按当前租户过滤，查不到或数量不足即含他租户资源，拒绝。
    private fun assertDeptPostRoleSameTenant(deptId: Int?, postIds: List<Int>?, roleIds: List<Int>?) {
        if (deptId != null && deptId > 0) {
            deptMapper.selectById(deptId) ?: throw ApiException("部门不存在或不属于当前租户", 500)
        }
        if (!roleIds.isNullOrEmpty()) {
            val found = roleMapper.selectBatchIds(roleIds)
            if (found.size != roleIds.size) throw ApiException("存在不属于当前租户的角色，操作被拒绝", 500)
        }
        if (!postIds.isNullOrEmpty()) {
            val found = postMapper.selectBatchIds(postIds)
            if (found.size != postIds.size) throw ApiException("存在不属于当前租户的岗位，操作被拒绝", 500)
        }
    }

    // ========== 列表 ==========

    // 用户列表：userName/phonenumber/status/部门(含子部门)/时间范围过滤 + 数据权限片段；行内拼 dept.deptName
    fun list(query: UserListQuery): Pair<List<Map<String, Any?>>, Long> {
        val wrapper = QueryWrapper<UserEntity>()
        if (!query.userName.isNullOrBlank()) wrapper.like("user_name", query.userName)
        if (!query.phonenumber.isNullOrBlank()) wrapper.like("phonenumber", query.phonenumber)
        if (!query.status.isNullOrBlank()) wrapper.eq("status", query.status)
        // 部门筛选：含子部门（对齐 NestJS/Go mpath 语义）—— 子查询命中部门 id
        if (query.deptId != null && query.deptId!! > 0) {
            wrapper.inSql(
                "dept_dept_id",
                "SELECT dept_id FROM sys_dept WHERE del_flag = '0' AND concat('.',mpath) like '%.${query.deptId}.%'",
            )
        }
        val begin = query.params?.get("beginTime")
        val end = query.params?.get("endTime")
        if (!begin.isNullOrBlank()) wrapper.ge("create_time", TimeUtil.bizDayStartUtc(begin))
        if (!end.isNullOrBlank()) wrapper.lt("create_time", TimeUtil.bizNextDayStartUtc(end))
        // 数据权限片段（别名 user/dept 已由片段内 user_id/dept_id 列名表达，单表查询直接拼）
        val dataScope = DataScopeContext.get()
        if (!dataScope.isNullOrBlank()) wrapper.apply(dataScopeToSingleTable(dataScope))
        wrapper.orderByAsc("create_time")

        val page = query.toPage<UserEntity>()
        val result = userMapper.selectPage(page, wrapper)
        // 批量取部门名（程序关联，避免 N+1 join）
        val deptIds = result.records.mapNotNull { it.deptId }.filter { it > 0 }.toSet()
        val deptNames = if (deptIds.isEmpty()) emptyMap() else
            deptMapper.selectBatchIds(deptIds).associate { it.deptId to it.deptName }
        val rows = result.records.map { user -> userListVO(user, deptNames) }
        return rows to result.total
    }

    // 导出用列表（不分页，复用 list 取全量 1w 条）
    fun listForExport(query: UserListQuery): List<Map<String, Any?>> {
        query.pageNum = 1
        query.pageSize = 10000
        return list(query).first
    }

    // 列表和详情使用相同目标用户范围，本端单表查询将别名换为实际列。
    private fun dataScopeToSingleTable(sql: String): String =
        sql.replace("user.user_id", "user_id")
            .replace("dept.dept_id", "dept_dept_id")

    // ========== 新增/编辑弹窗：角色+岗位下拉 ==========

    fun findByUserName(userName: String): UserEntity? = userMapper.selectByUserName(userName)

    // GET /system/user（userId=0）/ GET /system/user/:userId：返回 posts/roles 下拉；指定用户时附 data/postIds/roleIds
    fun getUserWithRolesAndPosts(userId: Int): Map<String, Any?> {
        val posts = postMapper.selectList(QueryWrapper<PostEntity>().orderByAsc("post_sort"))
        val roles = roleMapper.selectList(
            QueryWrapper<RoleEntity>().eq("del_flag", "0").orderByAsc("role_sort", "create_time"),
        )
        val result = linkedMapOf<String, Any?>(
            "posts" to posts.map { postAddFormVO(it) },
            "roles" to roles.map { roleAddFormVO(it) },
        )
        if (userId <= 0) return result

        val userQuery = QueryWrapper<UserEntity>().eq("user_id", userId).eq("del_flag", "0")
        DataScopeContext.get()?.takeIf { it.isNotBlank() }?.let { userQuery.apply(dataScopeToSingleTable(it)) }
        val user = userMapper.selectOne(userQuery) ?: throw BizErrors.bizError("NOT_FOUND")
        val postIds = relationMapper.selectPostIdsByUser(userId)
        val roleIds = relationMapper.selectRoleIdsByUser(userId)
        val userData = userToMap(user)
        userData["deptId"] = user.deptId?.takeIf { it > 0 }
        userData["dept"] = loadDeptMap(user.deptId)
        userData["posts"] = if (postIds.isEmpty()) emptyList() else
            postMapper.selectBatchIds(postIds).map { postUserVO(it) }
        userData["roles"] = if (roleIds.isEmpty()) emptyList() else
            roleMapper.selectBatchIds(roleIds).filter { it.delFlag == "0" }.map { roleUserVO(it) }

        result["user"] = userData
        result["postIds"] = postIds
        result["roleIds"] = roleIds
        return result
    }

    // ========== 新增 ==========

    @Transactional
    fun create(input: UserInput, operator: String) {
        val userName = input.userName ?: throw ApiException("用户名不能为空", 500)
        if (userMapper.selectByUserName(userName) != null) throw ApiException("该用户名已存在，请更换", 500)
        assertNoSuperAdminRole(input.roleIds)

        // 跨租户校验：部门/角色/岗位若属于他租户，拦截器过滤后查不到，此处显式拒绝
        // tenantId 优先用 input 显式值（租户注册流程无登录上下文，由 TenantService 显式带入），否则取当前登录租户
        val tenantId = input.tenantId ?: UserContext.require().tenantId
        assertDeptPostRoleSameTenant(input.deptId, input.postIds, input.roleIds)
        validAccountCount(tenantId, 1)

        val entity = input.toEntity()
        val rawPwd = if (!input.password.isNullOrBlank()) input.password!! else initPassword()
        entity.salt = ""
        entity.password = Crypto.hashBcrypt(rawPwd)
        entity.createBy = operator
        entity.updateBy = operator
        entity.userId = null
        userMapper.insert(entity)

        val uid = entity.userId!!
        if (!input.postIds.isNullOrEmpty()) relationMapper.insertUserPosts(uid, input.postIds!!)
        if (!input.roleIds.isNullOrEmpty()) relationMapper.insertUserRoles(uid, input.roleIds!!)
    }

    // ========== 编辑 ==========

    @Transactional
    fun update(input: UserInput, operator: String) {
        val userId = input.userId ?: throw ApiException("用户ID不能为空", 500)
        val existing = userMapper.selectById(userId) ?: throw ApiException("该用户不存在", 500)
        assertNotSuperAdminUser(userId)
        assertNoSuperAdminRole(input.roleIds)
        // 跨租户校验：部门/角色/岗位必须属于当前租户，防把他租户资源绑到本租户用户（对齐 NestJS resolveDept/resolvePosts/resolveRoles）
        assertDeptPostRoleSameTenant(input.deptId, input.postIds, input.roleIds)
        // userName 唯一性（排除自身）
        if (!input.userName.isNullOrBlank()) {
            val same = userMapper.selectByUserName(input.userName!!)
            if (same != null && same.userId != userId) throw ApiException("该用户名已存在，请更换", 500)
        }
        val oldRoleIds = relationMapper.selectRoleIdsByUser(userId).toSet()

        val entity = input.toEntity()
        entity.userId = userId
        entity.updateBy = operator
        // 不更新密码/盐（password/salt 标了 select=false，updateById 只更非 null 字段，这里本就不设）
        userMapper.updateById(entity)

        relationMapper.deleteUserPosts(userId)
        relationMapper.deleteUserRoles(userId)
        if (!input.postIds.isNullOrEmpty()) relationMapper.insertUserPosts(userId, input.postIds!!)
        if (!input.roleIds.isNullOrEmpty()) relationMapper.insertUserRoles(userId, input.roleIds!!)

        // 安全字段变更检测（角色/部门/状态/多会话关闭）→ 清安全缓存强制重登
        val newRoleIds = (input.roleIds ?: emptyList()).toSet()
        val roleChanged = oldRoleIds != newRoleIds
        val deptChanged = (existing.deptId ?: 0) != (input.deptId ?: 0)
        val statusChanged = !input.status.isNullOrBlank() && existing.status != input.status
        val multiSessionTurnedOff = input.allowMultiSession != null &&
            input.allowMultiSession == 0 && (existing.allowMultiSession ?: 0) != 0
        if (roleChanged || deptChanged || statusChanged || multiSessionTurnedOff) {
            invalidateSecurityCache(userId)
        } else {
            // 非安全字段：刷新在线会话显示缓存（不踢下线）
            refreshDisplayCache(userId, input.userName, input.nickName)
        }
    }

    // ========== 删除 ==========

    fun delete(userIds: List<Int>, operator: String) {
        if (userIds.isEmpty()) return
        for (uid in userIds) assertNotSuperAdminUser(uid)
        for (uid in userIds) {
            val patch = UserEntity().apply { userId = uid; updateBy = operator }
            userMapper.updateById(patch)
            userMapper.deleteById(uid) // 全局逻辑删除：置 del_flag='2'
            relationMapper.deleteUserRoles(uid)
            relationMapper.deleteUserPosts(uid)
            clearAllUserCache(uid)
        }
    }

    // ========== 重置密码 / 改状态 ==========

    fun resetPassword(userId: Int, password: String, operator: String) {
        assertNotSuperAdminUser(userId)
        userMapper.selectById(userId) ?: throw ApiException("用户不存在", 500)
        userMapper.updatePassword(userId, Crypto.hashBcrypt(password), "", operator)
        invalidateUserSessions(userId)
    }

    fun changeStatus(userId: Int, status: String, operator: String) {
        assertNotSuperAdminUser(userId)
        val existing = userMapper.selectById(userId) ?: throw ApiException("用户不存在", 500)
        val patch = UserEntity().apply { this.userId = userId; this.status = status; updateBy = operator }
        userMapper.updateById(patch)
        if (existing.status != status) invalidateSecurityCache(userId)
    }

    // ========== 个人中心 ==========

    // GET /system/user/profile：user(含 dept/posts/roles) + postGroup/roleGroup
    fun getProfile(userId: Int): Map<String, Any?> {
        val user = userMapper.selectById(userId) ?: throw ApiException("获取用户信息失败", 500)
        val roleIds = relationMapper.selectRoleIdsByUser(userId)
        val postIds = relationMapper.selectPostIdsByUser(userId)
        val roles = if (roleIds.isEmpty()) emptyList() else
            roleMapper.selectBatchIds(roleIds).filter { it.delFlag == "0" && it.status == "0" }
        val posts = if (postIds.isEmpty()) emptyList() else postMapper.selectBatchIds(postIds)

        val userData = userToMap(user)
        userData["dept"] = loadDeptMap(user.deptId)
        userData["posts"] = posts.map { postUserVO(it) }
        userData["roles"] = roles.map { roleUserVO(it) }

        return mapOf(
            "user" to userData,
            "roleGroup" to roles.joinToString("、") { it.roleName ?: "" },
            "postGroup" to posts.joinToString("、") { it.postName ?: "" },
        )
    }

    // PUT /system/user/profile：只允许更新 nickName/email/phonenumber/sex/avatar
    fun updateProfile(userId: Int, nickName: String?, email: String?, phonenumber: String?, sex: String?, avatar: String?) {
        val patch = UserEntity().apply {
            this.userId = userId
            this.nickName = nickName
            this.email = email
            this.phonenumber = phonenumber
            this.sex = sex
            this.avatar = avatar
        }
        userMapper.updateById(patch)
    }

    // PUT /system/user/profile/updatePwd：校验旧密码 → 改新密码 → 强制重登
    fun updateSelfPassword(userId: Int, oldPassword: String, newPassword: String) {
        val full = userMapper.selectWithPassword(userId) ?: throw ApiException("用户不存在", 500)
        if (!Crypto.checkBcrypt(oldPassword, full.password)) throw ApiException("旧密码错误", 500)
        userMapper.updatePassword(userId, Crypto.hashBcrypt(newPassword), "", full.userName ?: "")
        invalidateUserSessions(userId)
    }

    // ========== authRole ==========

    // GET /system/user/authRole/:userId：user(含 dept/posts/roles) + roles(全部角色带 flag)
    fun getAuthRole(userId: Int): Map<String, Any?> {
        val user = userMapper.selectById(userId) ?: throw ApiException("用户不存在", 500)
        val allRoles = roleMapper.selectList(
            QueryWrapper<RoleEntity>().eq("del_flag", "0").orderByAsc("role_sort", "create_time"),
        )
        val userRoleIds = relationMapper.selectRoleIdsByUser(userId).toSet()
        val postIds = relationMapper.selectPostIdsByUser(userId)

        val rolesVO = allRoles.map { role ->
            roleAddFormVO(role).toMutableMap().apply { this["flag"] = role.roleId in userRoleIds }
        }

        val userData = userToMap(user)
        userData["dept"] = loadDeptMap(user.deptId)
        userData["posts"] = if (postIds.isEmpty()) emptyList() else
            postMapper.selectBatchIds(postIds).map { postUserVO(it) }
        userData["roles"] = if (userRoleIds.isEmpty()) emptyList() else
            roleMapper.selectBatchIds(userRoleIds).filter { it.delFlag == "0" }.map { roleUserVO(it) }

        return mapOf("user" to userData, "roles" to rolesVO)
    }

    // PUT /system/user/authRole：重设用户角色 → 清安全缓存
    @Transactional
    fun updateAuthRole(userId: Int, roleIds: List<Int>, operator: String) {
        assertNotSuperAdminUser(userId)
        assertNoSuperAdminRole(roleIds)
        // 跨租户校验：目标用户必须属于当前租户（selectById 已被拦截器按租户过滤），否则拒绝——
        // 否则即便 updateById 是 0 行，后续对不受拦截器保护的 sys_user_role 中间表的删/插仍会改掉他租户用户角色（对齐 NestJS findById 拒绝）
        userMapper.selectById(userId) ?: throw ApiException("用户不存在或不属于当前租户", 500)
        // 角色必须属于当前租户，防把他租户角色赋给用户（对齐 NestJS resolveRoles）
        assertDeptPostRoleSameTenant(null, null, roleIds)
        val patch = UserEntity().apply { this.userId = userId; updateBy = operator }
        userMapper.updateById(patch)
        relationMapper.deleteUserRoles(userId)
        if (roleIds.isNotEmpty()) relationMapper.insertUserRoles(userId, roleIds)
        invalidateSecurityCache(userId)
    }

    // ========== 分页偏好 ==========

    // GET /system/user/pref/pagination：挡位配置(config) + 各位置 pageSize 映射
    fun getPaginationPref(userId: Int): Map<String, Any?> {
        val config = configMapper.selectByConfigKey("pagination_page_sizes_admin")
        return mapOf(
            "pageSizes" to parsePageSizes(config?.configValue),
            "pagination" to getPaginationMap(userId),
        )
    }

    // PUT /system/user/pref/pagination：保存某位置 pageSize（读-改-写整张 JSON 映射）
    fun setPaginationPref(userId: Int, key: String, size: Int) {
        val row = uiPrefMapper.selectByUserId(userId)
        if (row == null) {
            val entity = SysUiPrefEntity().apply {
                this.userId = userId
                pagination = mapper.writeValueAsString(mapOf(key to size))
            }
            uiPrefMapper.insert(entity)
            return
        }
        val prefMap = parsePaginationMap(row.pagination, userId).toMutableMap()
        prefMap[key] = size
        val patch = SysUiPrefEntity().apply { id = row.id; pagination = mapper.writeValueAsString(prefMap) }
        uiPrefMapper.updateById(patch)
    }

    private fun getPaginationMap(userId: Int): Map<String, Int> {
        val row = uiPrefMapper.selectByUserId(userId) ?: return emptyMap()
        return parsePaginationMap(row.pagination, userId)
    }

    // 挡位 JSON 数组解析（DB 是系统边界：非法返回 null 由前端兜底全集）
    private fun parsePageSizes(raw: String?): List<Int>? {
        if (raw.isNullOrBlank()) return null
        return try {
            val sizes: List<Int> = mapper.readValue(raw)
            if (sizes.isEmpty() || sizes.any { it <= 0 }) null else sizes
        } catch (e: Exception) {
            log.error("分页挡位 JSON 解析失败", e)
            null
        }
    }

    private fun parsePaginationMap(raw: String?, userId: Int): Map<String, Int> {
        if (raw.isNullOrBlank()) return emptyMap()
        return try {
            mapper.readValue(raw)
        } catch (e: Exception) {
            log.error("分页偏好 JSON 解析失败 admin:$userId", e)
            emptyMap()
        }
    }

    // ========== 导入 ==========

    @Transactional
    fun importUsers(rows: List<ImportedUserRow>, operator: String): Int {
        val tenantId = UserContext.require().tenantId
        validAccountCount(tenantId, rows.size)
        var count = 0
        for (row in rows) {
            if (row.userName.isBlank() || row.nickName.isBlank() || row.password.isBlank()) {
                throw ApiException("用户账号、用户昵称、用户密码不能为空", 500)
            }
            if (userMapper.selectByUserName(row.userName) != null) throw ApiException("用户账号已存在，请检查", 500)
            // 导入行带了 deptId 则校验属于本租户（拦截器过滤后查不到即跨租户）；否则不挂部门
            val resolvedDeptId: Int? = if (row.deptId != null && row.deptId!! > 0) {
                val dept = deptMapper.selectById(row.deptId!!)
                    ?: throw ApiException("部门 ${row.deptId} 不存在或不属于当前租户", 500)
                dept.deptId
            } else null
            val entity = UserEntity().apply {
                userName = row.userName
                nickName = row.nickName
                phonenumber = row.phonenumber
                password = Crypto.hashBcrypt(row.password)
                salt = ""
                status = row.status.ifBlank { "0" }
                deptId = resolvedDeptId
                createBy = operator
                updateBy = operator
            }
            userMapper.insert(entity)
            count++
        }
        return count
    }

    private fun initPassword(): String =
        configMapper.selectByConfigKey("sys.user.initPassword")?.configValue?.takeIf { it.isNotBlank() } ?: "123456"

    // 校验租户账号数未超套餐上限（accountCount=0 表示不限；系统租户不限）（对齐 NestJS validAccountCount）
    private fun validAccountCount(tenantId: Int, addCount: Int) {
        if (tenantId == 0) return
        val tenant = tenantMapper.selectById(tenantId) ?: return
        val limit = tenant.accountCount ?: 0
        if (limit <= 0) return
        val current = userMapper.selectCount(QueryWrapper<UserEntity>().eq("tenant_id", tenantId))
        if (current + addCount > limit) {
            throw ApiException("当前租户账号数已达上限（$limit），无法新增", 500)
        }
    }

    companion object {
        private const val SUPER_ADMIN_USER_ID = 1
        private const val SUPER_ADMIN_ROLE_ID = 1
    }

    // ========== 私有：VO 映射 ==========

    private fun userListVO(user: UserEntity, deptNames: Map<Int?, String?>): Map<String, Any?> {
        val deptId = user.deptId?.takeIf { it > 0 }
        val deptName = deptId?.let { deptNames[it] }
        return linkedMapOf(
            "userId" to user.userId,
            "userName" to user.userName,
            "nickName" to user.nickName,
            "userType" to user.userType,
            "email" to user.email,
            "phonenumber" to user.phonenumber,
            "sex" to user.sex,
            "avatar" to user.avatar,
            "status" to user.status,
            "loginIp" to user.loginIp,
            "loginDate" to user.loginDate,
            "deptId" to deptId,
            "allowMultiSession" to user.allowMultiSession,
            "createBy" to user.createBy,
            "createTime" to user.createTime,
            "updateBy" to user.updateBy,
            "updateTime" to user.updateTime,
            "remark" to user.remark,
            // 前端列表读 row.dept.deptName；无部门返回 null
            "dept" to deptName?.let { mapOf("deptName" to it) },
        )
    }

    // 用户实体 → 可写 map（不含 password/salt，二者 select=false 不会被查出）
    private fun userToMap(user: UserEntity): LinkedHashMap<String, Any?> = linkedMapOf(
        "userId" to user.userId,
        "userName" to user.userName,
        "nickName" to user.nickName,
        "userType" to user.userType,
        "email" to user.email,
        "phonenumber" to user.phonenumber,
        "sex" to user.sex,
        "avatar" to user.avatar,
        "status" to user.status,
        "loginIp" to user.loginIp,
        "loginDate" to user.loginDate,
        "deptId" to user.deptId?.takeIf { it > 0 },
        "allowMultiSession" to user.allowMultiSession,
        "createBy" to user.createBy,
        "createTime" to user.createTime,
        "updateBy" to user.updateBy,
        "updateTime" to user.updateTime,
        "remark" to user.remark,
    )

    private fun loadDeptMap(deptId: Int?): Map<String, Any?>? {
        if (deptId == null || deptId <= 0) return null
        val dept = deptMapper.selectById(deptId) ?: return null
        if (dept.delFlag != "0") return null
        return deptDetailVO(dept)
    }

    private fun deptDetailVO(dept: DeptEntity): Map<String, Any?> = linkedMapOf(
        "deptId" to dept.deptId,
        "parentDeptId" to dept.parentDeptId?.takeIf { it != 0 },
        "deptName" to dept.deptName,
        "orderNum" to dept.orderNum,
        "leader" to dept.leader,
        "phone" to dept.phone,
        "email" to dept.email,
        "status" to dept.status,
        "delFlag" to dept.delFlag,
        "mpath" to dept.mpath,
        "remark" to dept.remark,
        "createTime" to dept.createTime,
        "updateTime" to dept.updateTime,
        "createBy" to dept.createBy,
        "updateBy" to dept.updateBy,
    )

    // 角色下拉精简 VO（新增/编辑/authRole 列表用）
    private fun roleAddFormVO(r: RoleEntity): Map<String, Any?> = linkedMapOf(
        "roleId" to r.roleId,
        "roleName" to r.roleName,
        "roleKey" to r.roleKey,
        "roleSort" to r.roleSort,
        "status" to r.status,
        "createTime" to r.createTime,
        "createBy" to r.createBy,
        "remark" to r.remark,
    )

    // 角色嵌入用户响应的完整 VO
    private fun roleUserVO(r: RoleEntity): Map<String, Any?> = linkedMapOf(
        "roleId" to r.roleId,
        "roleName" to r.roleName,
        "roleKey" to r.roleKey,
        "roleSort" to r.roleSort,
        "dataScope" to r.dataScope,
        "menuCheckStrictly" to r.menuCheckStrictly,
        "deptCheckStrictly" to r.deptCheckStrictly,
        "delFlag" to r.delFlag,
        "status" to r.status,
        "createTime" to r.createTime,
        "updateTime" to r.updateTime,
        "createBy" to r.createBy,
        "updateBy" to r.updateBy,
        "remark" to r.remark,
    )

    private fun postAddFormVO(p: PostEntity): Map<String, Any?> = linkedMapOf(
        "postId" to p.postId,
        "postCode" to p.postCode,
        "postName" to p.postName,
        "postSort" to p.postSort,
        "status" to p.status,
        "createTime" to p.createTime,
        "createBy" to p.createBy,
        "remark" to p.remark,
    )

    private fun postUserVO(p: PostEntity): Map<String, Any?> = linkedMapOf(
        "postId" to p.postId,
        "postCode" to p.postCode,
        "postName" to p.postName,
        "postSort" to p.postSort,
        "status" to p.status,
        "createTime" to p.createTime,
        "updateTime" to p.updateTime,
        "createBy" to p.createBy,
        "updateBy" to p.updateBy,
        "remark" to p.remark,
    )

    // ========== 私有：Redis 缓存失效 ==========

    // 删除用户时清全部缓存（会话 + 显示 + 权限），强制下线
    private fun clearAllUserCache(userId: Int) {
        redis.delete(
            listOf(
                RedisKeys.adminToken(userId), RedisKeys.adminTokens(userId),
                RedisKeys.adminName(userId), RedisKeys.adminNickName(userId),
                RedisKeys.adminDeptId(userId), RedisKeys.adminDeptName(userId),
                RedisKeys.adminPermissions(userId), RedisKeys.adminRoleKeys(userId), RedisKeys.adminRoles(userId),
            ),
        )
        clearOnlineSessions(userId)
    }

    // 仅清会话（token + online + 密码版本递增），用于改密
    private fun invalidateUserSessions(userId: Int) {
        redis.delete(listOf(RedisKeys.adminToken(userId), RedisKeys.adminTokens(userId)))
        clearOnlineSessions(userId)
        bumpVersionIfExists(userId)
    }

    // 清会话 + 权限/角色/部门缓存（安全字段变更），强制重登 + 鉴权回源
    private fun invalidateSecurityCache(userId: Int) {
        invalidateUserSessions(userId)
        redis.delete(
            listOf(
                RedisKeys.adminPermissions(userId), RedisKeys.adminRoleKeys(userId), RedisKeys.adminRoles(userId),
                RedisKeys.adminDeptId(userId), RedisKeys.adminDeptName(userId),
            ),
        )
    }

    // 非安全字段变更：刷新在线显示缓存（保留原 TTL，不踢下线）
    private fun refreshDisplayCache(userId: Int, userName: String?, nickName: String?) {
        try {
            val ttl = redis.getExpire(RedisKeys.adminName(userId))
            if (ttl <= 0) return
            val ttlDur = java.time.Duration.ofSeconds(ttl)
            if (!userName.isNullOrBlank()) redis.opsForValue().set(RedisKeys.adminName(userId), userName, ttlDur)
            if (!nickName.isNullOrBlank()) redis.opsForValue().set(RedisKeys.adminNickName(userId), nickName, ttlDur)
        } catch (e: Exception) {
            log.error("刷新在线显示缓存失败 user=$userId", e)
        }
    }

    // 每次改密递增版本，使连续改密同样能够撤销旧会话。
    private fun bumpVersionIfExists(userId: Int) {
        if (redis.hasKey(RedisKeys.adminVersion(userId))) {
            redis.opsForValue().increment(RedisKeys.adminVersion(userId))
        }
    }

    // 扫描删除该用户全部在线会话 key（qadmin:admin:online:<uid>:*），对齐 Go clearAdminOnlineSessions
    private fun clearOnlineSessions(userId: Int) {
        val options = ScanOptions.scanOptions().match(RedisKeys.adminOnlinePattern(userId)).count(50).build()
        redis.scan(options).use { cursor ->
            val keys = mutableListOf<String>()
            while (cursor.hasNext()) keys.add(cursor.next())
            if (keys.isNotEmpty()) redis.delete(keys)
        }
    }
}

// Excel 导入行（对齐 Go ImportedUserRow）
data class ImportedUserRow(
    val userName: String,
    val nickName: String,
    val phonenumber: String,
    val password: String,
    val status: String,
    val deptId: Int? = null,
)
