package com.qadmin.security

import com.fasterxml.jackson.databind.ObjectMapper
import com.fasterxml.jackson.module.kotlin.readValue
import com.qadmin.common.ApiException
import com.qadmin.common.DataScope
import com.qadmin.common.UserContext
import com.qadmin.modules.system.i18n.BizErrors
import com.qadmin.shared.RedisKeys
import org.aspectj.lang.annotation.Aspect
import org.aspectj.lang.annotation.Before
import org.springframework.core.annotation.Order
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.stereotype.Component

// 数据权限（对齐 NestJS DataScopeInterceptor）：按角色 dataScope(1-5) 拼 SQL 片段写入 DataScopeContext。
// admin 或 dataScope=1 → 全部数据(空片段)；无部门用户 3/4 降级仅本人；fail-closed 默认仅本人。
// alias 白名单校验防注入；与三端拼 SQL 口径一致（程序关联，无外键）。
@Aspect
@Component
@Order(3)
class DataScopeAspect(
    private val redis: StringRedisTemplate,
    private val mapper: ObjectMapper,
) {
    private val aliasPattern = Regex("^[a-zA-Z][a-zA-Z0-9_]*$")

    @Before("@annotation(ds)")
    fun apply(ds: DataScope) {
        val uid = UserContext.require().userId
        if (!aliasPattern.matches(ds.deptAlias) || !aliasPattern.matches(ds.userAlias)) {
            throw ApiException("非法参数", 400)
        }
        val rolesJson = redis.opsForValue().get(RedisKeys.adminRoles(uid)) ?: throw BizErrors.bizError("SESSION_EXPIRED")
        val roles: List<Map<String, Any?>> = mapper.readValue(rolesJson)
        if (roles.any { it["roleKey"] == "admin" }) {
            DataScopeContext.clear()
            return
        }
        val deptId = redis.opsForValue().get(RedisKeys.adminDeptId(uid))?.toIntOrNull()
        val sb = StringBuilder()
        for (role in roles) {
            val roleId = (role["roleId"] as? Number)?.toInt()
            when (role["dataScope"]?.toString()) {
                "1" -> { DataScopeContext.clear(); return }
                "2" -> sb.append(" OR ${ds.deptAlias}.dept_id IN ( SELECT dept_id FROM sys_role_dept WHERE role_id = $roleId )")
                "3" -> if (deptId != null) sb.append(" OR ${ds.deptAlias}.dept_id = $deptId") else sb.append(" OR ${ds.userAlias}.user_id = $uid")
                "4" -> if (deptId != null) sb.append(" OR ${ds.deptAlias}.dept_id IN ( SELECT dept_id FROM sys_dept WHERE concat('.',mpath) like '%.$deptId.%')") else sb.append(" OR ${ds.userAlias}.user_id = $uid")
                "5" -> sb.append(" OR ${ds.userAlias}.user_id = $uid")
            }
        }
        val sql = if (sb.isEmpty()) " OR ${ds.userAlias}.user_id = $uid" else sb.toString()
        DataScopeContext.set("(" + sql.substring(4) + ")")
    }
}
