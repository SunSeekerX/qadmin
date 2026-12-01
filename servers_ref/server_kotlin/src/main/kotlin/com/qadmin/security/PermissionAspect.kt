package com.qadmin.security

import com.fasterxml.jackson.databind.ObjectMapper
import com.fasterxml.jackson.module.kotlin.readValue
import com.qadmin.common.Logical
import com.qadmin.common.RequiresPermissions
import com.qadmin.common.RequiresRoles
import com.qadmin.common.UserContext
import com.qadmin.modules.system.i18n.BizErrors
import com.qadmin.shared.RedisKeys
import org.aspectj.lang.annotation.Aspect
import org.aspectj.lang.annotation.Before
import org.springframework.core.annotation.Order
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Component

// 接口权限/角色校验（对齐 NestJS RolePermissionAuthGuard）：读 Redis 缓存的权限/角色；
// admin 或 *:*:* 放行；缓存缺失 401；不满足 403。
@Aspect
@Component
@Order(1)
class PermissionAspect(
    private val redis: StringRedisTemplate,
    private val mapper: ObjectMapper,
) {
    @Before("@annotation(rp)")
    fun checkPermissions(rp: RequiresPermissions) {
        checkPermissions(UserContext.require().userId, rp.value.toList(), rp.logical)
    }

    fun requirePermission(userId: Int, permission: String) {
        checkPermissions(userId, listOf(permission), Logical.OR)
    }

    private fun checkPermissions(uid: Int, required: List<String>, logical: Logical) {
        val roleKeys = readRoleKeys(uid)
        if (roleKeys.contains("admin")) return
        val permsJson = redis.opsForValue().get(RedisKeys.adminPermissions(uid)) ?: throw BizErrors.bizError("SESSION_EXPIRED")
        val perms: List<String> = mapper.readValue(permsJson)
        if (perms.contains("*:*:*")) return
        val ok = if (logical == Logical.AND) required.all { perms.contains(it) } else required.any { perms.contains(it) }
        if (!ok) throw BizErrors.bizError("FORBIDDEN")
    }

    @Before("@annotation(rr)")
    fun checkRoles(rr: RequiresRoles) {
        val uid = UserContext.require().userId
        val roleKeys = readRoleKeys(uid)
        if (roleKeys.contains("admin")) return
        val required = rr.value.toList()
        val ok = if (rr.logical == Logical.AND) required.all { roleKeys.contains(it) } else required.any { roleKeys.contains(it) }
        if (!ok) throw BizErrors.bizError("FORBIDDEN")
    }

    private fun readRoleKeys(uid: Int): List<String> {
        val json = redis.opsForValue().get(RedisKeys.adminRoleKeys(uid)) ?: throw BizErrors.bizError("SESSION_EXPIRED")
        return mapper.readValue(json)
    }
}
