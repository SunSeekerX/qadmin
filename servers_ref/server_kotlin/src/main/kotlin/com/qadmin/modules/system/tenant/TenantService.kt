package com.qadmin.modules.system.tenant

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper
import com.baomidou.mybatisplus.core.metadata.OrderItem
import com.baomidou.mybatisplus.extension.plugins.pagination.Page
import com.qadmin.common.ApiException
import com.qadmin.shared.RedisKeys
import com.qadmin.modules.system.RelationMapper
import com.qadmin.modules.system.config.ConfigMapper
import com.qadmin.modules.system.role.RoleEntity
import com.qadmin.modules.system.role.RoleMapper
import com.qadmin.modules.system.role.RoleService
import com.qadmin.modules.system.user.UserInput
import com.qadmin.modules.system.user.UserService
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Service
import org.springframework.transaction.annotation.Transactional

// 租户服务（对标 NestJS TenantService 的管理 CRUD 部分）。
// 软删 del_flag 由 MP 全局逻辑删除处理（deleteById 即软删，查询自动加 del_flag='0'）。
// 审计列由 MetaObjectHandler 自动填充。name/website 查重；系统租户(tenant_id=0)禁改禁删。
// 说明：NestJS createTenant 还会在租户上下文内建管理员角色+用户并回填 contactUserId，
// 本基座按本轮范围只做租户记录的管理 CRUD，不联动 role/user（见模块 issues 说明）。
@Service
class TenantService(
    private val tenantMapper: TenantMapper,
    private val configMapper: ConfigMapper,
    private val packageService: TenantPackageService,
    private val roleService: RoleService,
    private val roleMapper: RoleMapper,
    private val relationMapper: RelationMapper,
    private val userService: UserService,
    private val redis: StringRedisTemplate,
) {

    companion object {
        // 系统内置租户编号（平台超管所在），禁止编辑/删除
        const val SYSTEM_TENANT_ID = 0
    }

    // 分页查询（create_time 升序，对齐 NestJS order）
    fun list(dto: TenantListDto): Pair<List<TenantEntity>, Long> {
        val page: Page<TenantEntity> = dto.toPage()
        if (dto.orderByColumn.isNullOrBlank()) page.addOrder(OrderItem.asc("create_time"))
        val result = tenantMapper.selectPage(page, buildWrapper(dto))
        return result.records to result.total
    }

    private fun buildWrapper(dto: TenantListDto): QueryWrapper<TenantEntity> {
        val wrapper = QueryWrapper<TenantEntity>()
        if (!dto.name.isNullOrBlank()) wrapper.like("name", dto.name)
        if (!dto.status.isNullOrBlank()) wrapper.eq("status", dto.status)
        return wrapper
    }

    fun getSimpleList(): List<Map<String, Any?>> =
        tenantMapper.selectList(
            QueryWrapper<TenantEntity>()
                .select("tenant_id", "name")
                .eq("del_flag", "0")
                .eq("status", "0")
                .orderByAsc("create_time"),
        ).map { mapOf("tenantId" to it.tenantId, "name" to it.name) }

    fun getTenantIdByWebsite(website: String?): Int? {
        if (website.isNullOrBlank()) return null
        return tenantMapper.selectOne(
            QueryWrapper<TenantEntity>()
                .select("tenant_id")
                .eq("website", website)
                .eq("del_flag", "0")
                .eq("status", "0")
                .orderByAsc("tenant_id")
                .last("limit 1"),
        )?.tenantId
    }

    fun getTenantIdByName(name: String?): Int? {
        if (name.isNullOrBlank()) return null
        return tenantMapper.selectOne(
            QueryWrapper<TenantEntity>()
                .select("tenant_id")
                .eq("name", name)
                .eq("del_flag", "0")
                .eq("status", "0")
                .last("limit 1"),
        )?.tenantId
    }

    fun getTenantIdList(): List<Int> =
        tenantMapper.selectList(
            QueryWrapper<TenantEntity>()
                .select("tenant_id")
                .eq("del_flag", "0")
                .eq("status", "0")
                .orderByAsc("tenant_id"),
        ).mapNotNull { it.tenantId }

    fun findById(tenantId: Int): TenantEntity? = tenantMapper.selectById(tenantId)

    // 某租户套餐可用菜单编号；系统租户(0)返回 null 表示不受套餐限制，供角色菜单约束与菜单树过滤
    fun getTenantAllowedMenuIds(tenantId: Int): List<Int>? {
        if (tenantId == SYSTEM_TENANT_ID) return null
        val tenant = tenantMapper.selectById(tenantId) ?: return emptyList()
        val packageId = tenant.packageId ?: return emptyList()
        val pkg = packageService.findById(packageId) ?: return emptyList()
        return parseMenuIds(pkg.menuIds)
    }

    // 新增租户（name/website 查重）
    fun create(tenant: TenantEntity) {
        validNameDuplicate(tenant.name, null)
        validWebsiteDuplicate(tenant.website, null)
        tenant.tenantId = null
        if (tenant.website == null) tenant.website = ""
        if (tenant.status == null) tenant.status = "0"
        tenant.delFlag = "0"
        tenantMapper.insert(tenant)
    }

    @Transactional
    fun registerTenant(dto: TenantRegisterDto) {
        val enabled = findConfigValue("tenant_register_enabled")
        if (enabled != "true" && enabled != "1" && enabled != "Y") throw ApiException("租户注册未开放")

        val packageIdStr = findConfigValue("tenant_register_package_id")
        val packageId = packageIdStr?.toIntOrNull() ?: 0
        if (packageId <= 0) throw ApiException("租户注册套餐未配置")
        val pkg = packageService.findById(packageId)
        if (pkg == null || pkg.delFlag != "0" || pkg.status != "0") throw ApiException("租户注册套餐不存在或已停用")

        val tenantName = dto.name?.trim().orEmpty()
        val username = dto.username?.trim().orEmpty()
        val password = dto.password.orEmpty()
        val uuid = dto.uuid?.trim().orEmpty()
        val code = dto.code?.trim().orEmpty()
        if (tenantName.isBlank()) throw ApiException("租户名不能为空")
        if (username.isBlank()) throw ApiException("管理员账号不能为空")
        if (password.isBlank()) throw ApiException("管理员密码不能为空")
        if (uuid.isBlank() || code.isBlank()) throw ApiException("请输入验证码")

        val captchaKey = RedisKeys.captchaImg(uuid)
        val stored = redis.opsForValue().get(captchaKey)
        redis.delete(captchaKey)
        if (stored == null || !stored.equals(code, ignoreCase = true)) {
            throw ApiException("验证码错误或已过期")
        }

        validNameDuplicate(tenantName, null)
        val tenant = TenantEntity().apply {
            name = tenantName
            contactName = dto.contactName ?: ""
            contactMobile = dto.contactMobile ?: ""
            website = ""
            status = "0"
            this.packageId = packageId
            accountCount = 0
            delFlag = "0"
        }
        tenantMapper.insert(tenant)

        val role = RoleEntity().apply {
            roleName = "租户管理员"
            roleKey = "tenant_admin"
            roleSort = 0
            dataScope = "1"
            menuCheckStrictly = 1
            deptCheckStrictly = 1
            status = "0"
            delFlag = "0"
            tenantId = tenant.tenantId
            remark = "系统自动生成"
        }
        val menuIds = parseMenuIds(pkg.menuIds)
        roleService.create(role, menuIds)

        val user = UserInput().apply {
            userName = username
            nickName = username
            this.password = password
            status = "0"
            deptId = null
            tenantId = tenant.tenantId
            allowMultiSession = 0
            roleIds = listOfNotNull(role.roleId)
            postIds = emptyList()
        }
        userService.create(user, "register")

        val createdUserId = userService.findByUserName(username)?.userId
            ?: throw ApiException("租户管理员创建失败")
        tenant.contactUserId = createdUserId
        tenantMapper.updateById(tenant)
    }

    // 修改租户（系统租户禁改；改了 name/website 时查重，排除自身）
    fun update(tenant: TenantEntity) {
        val tenantId = tenant.tenantId ?: throw ApiException("缺少租户编号")
        if (tenantId == SYSTEM_TENANT_ID) throw ApiException("系统租户不允许修改")
        findById(tenantId) ?: throw ApiException("租户不存在")
        validNameDuplicate(tenant.name, tenantId)
        validWebsiteDuplicate(tenant.website, tenantId)
        if (tenant.website == null) tenant.website = ""
        tenantMapper.updateById(tenant)
    }

    // 删除租户（系统租户禁删；deleteById 即软删 del_flag='2'）
    fun delete(tenantIds: List<Int>) {
        if (tenantIds.isEmpty()) return
        if (tenantIds.contains(SYSTEM_TENANT_ID)) throw ApiException("系统租户不允许删除")
        tenantIds.forEach { tenantMapper.deleteById(it) }
    }

    // 套餐菜单变更入口，供 package service 级联调用：更新所有用该套餐的租户的角色权限
    @Transactional
    fun onPackageMenuChange(packageId: Int, menuIds: List<Int>) {
        val tenants = tenantMapper.selectList(
            QueryWrapper<TenantEntity>().eq("package_id", packageId).eq("del_flag", "0"),
        )
        for (tenant in tenants) updateTenantRoleMenu(tenant.tenantId!!, menuIds)
    }

    // 级联更新某租户所有角色的菜单：管理员角色替换为套餐菜单，其他角色取交集
    // 使用 selectByTenantIdIgnoreLine 绕开租户行级过滤（当前登录者是平台超管 tenantId=0，
    // 不能让过滤器追加 tenant_id=0 来查业务租户的角色）
    private fun updateTenantRoleMenu(tenantId: Int, menuIds: List<Int>) {
        val allowedSet = menuIds.toSet()
        val roles = roleMapper.selectByTenantIdIgnoreLine(tenantId)
        for (role in roles) {
            val roleId = role.roleId ?: continue
            val newMenuIds: List<Int> = if (role.roleKey == "tenant_admin") {
                // 管理员角色：替换为套餐全部菜单
                menuIds
            } else {
                // 其他角色：与套餐菜单取交集（移除超出套餐的菜单）
                relationMapper.selectMenuIdsByRole(roleId).filter { it in allowedSet }
            }
            relationMapper.deleteRoleMenus(roleId)
            if (newMenuIds.isNotEmpty()) relationMapper.insertRoleMenus(roleId, newMenuIds)
        }
    }

    // 统计仍在使用某套餐的租户数（删除套餐前校验，防悬空 package_id）
    fun countByPackageId(packageId: Int): Long =
        tenantMapper.selectCount(QueryWrapper<TenantEntity>().eq("package_id", packageId))

    // 校验租户名唯一（排除自身）
    private fun validNameDuplicate(name: String?, excludeId: Int?) {
        if (name.isNullOrBlank()) return
        val wrapper = QueryWrapper<TenantEntity>().eq("name", name)
        if (excludeId != null) wrapper.ne("tenant_id", excludeId)
        if (tenantMapper.selectCount(wrapper) > 0) throw ApiException("租户名已存在，请更换")
    }

    // 校验绑定域名唯一（空域名不参与，排除自身）
    private fun validWebsiteDuplicate(website: String?, excludeId: Int?) {
        if (website.isNullOrBlank()) return
        val wrapper = QueryWrapper<TenantEntity>().eq("website", website)
        if (excludeId != null) wrapper.ne("tenant_id", excludeId)
        if (tenantMapper.selectCount(wrapper) > 0) throw ApiException("该域名已被其他租户绑定，请更换")
    }

    private fun findConfigValue(key: String): String? =
        configMapper.selectByConfigKey(key)?.configValue

    private fun parseMenuIds(raw: String?): List<Int> =
        raw?.trim()
            ?.removePrefix("[")
            ?.removeSuffix("]")
            ?.split(",")
            ?.mapNotNull { it.trim().toIntOrNull() }
            ?.filter { it > 0 }
            ?: emptyList()
}
