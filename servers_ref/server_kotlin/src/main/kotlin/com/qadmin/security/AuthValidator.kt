package com.qadmin.security

import com.qadmin.common.LoginUser
import com.qadmin.modules.system.i18n.BizErrors
import com.qadmin.shared.RedisKeys
import org.springframework.data.redis.core.StringRedisTemplate
import org.springframework.jdbc.core.JdbcTemplate
import org.springframework.stereotype.Component

// 状态化 token 校验（对齐 NestJS validateToken）：
// ①token 必须在 Redis 单会话 key 命中 或 在多会话 Set 中；②pv==Redis 版本号；
// ③回源 DB 校验用户存在/未删除/未停用；④JWT tenantId==DB 真实 tenantId（不信任 payload）。
@Component
class AuthValidator(
    private val jwt: JwtService,
    private val redis: StringRedisTemplate,
    private val jdbc: JdbcTemplate,
) {
    fun validate(token: String): LoginUser {
        val decoded = try {
            jwt.verify(token)
        } catch (e: Exception) {
            throw BizErrors.bizError("SESSION_EXPIRED")
        }
        val userId = decoded.getClaim("userId").asInt() ?: throw BizErrors.bizError("SESSION_EXPIRED")
        val pv = decoded.getClaim("pv").asInt() ?: 0
        val jwtTenant = decoded.getClaim("tenantId").asInt() ?: 0
        val sid = decoded.getClaim("sid").asString()

        // token 命中（单会话 或 多会话集合）
        val single = redis.opsForValue().get(RedisKeys.adminToken(userId))
        val inMulti = redis.opsForSet().isMember(RedisKeys.adminTokens(userId), token) == true
        if (single != token && !inMulti) throw BizErrors.bizError("SESSION_EXPIRED")

        // 密码版本号
        val ver = redis.opsForValue().get(RedisKeys.adminVersion(userId))
        if (ver == null || ver.toIntOrNull() != pv) throw BizErrors.bizError("USER_INFO_CHANGED")

        // 回源 DB（sys_user，跟随原 user 表的反引号写法）
        val rows = jdbc.query(
            "SELECT user_name, status, del_flag, tenant_id FROM `sys_user` WHERE user_id = ?",
            { rs, _ ->
                AuthRow(rs.getString("user_name"), rs.getString("status"), rs.getString("del_flag"), rs.getInt("tenant_id"))
            },
            userId,
        )
        val row = rows.firstOrNull() ?: throw BizErrors.bizError("USER_INFO_CHANGED")
        if (row.delFlag != "0") throw BizErrors.bizError("USER_INFO_CHANGED")
        if (row.status != "0") throw BizErrors.bizError("USER_DISABLED")
        if (row.tenantId != jwtTenant) throw BizErrors.bizError("SESSION_EXPIRED")

        if (row.tenantId != 0) {
            val tenant = jdbc.query(
                "SELECT name, status, (expire_time IS NOT NULL AND expire_time < UTC_TIMESTAMP()) AS expired FROM sys_tenant WHERE tenant_id = ? AND del_flag = '0'",
                { rs, _ -> TenantAuthRow(rs.getString("name") ?: "", rs.getString("status"), rs.getBoolean("expired")) },
                row.tenantId,
            ).firstOrNull() ?: throw BizErrors.bizError("TENANT_NOT_EXIST")
            if (tenant.status != "0") throw BizErrors.bizError("TENANT_DISABLED", mapOf("name" to tenant.name))
            if (tenant.expired) throw BizErrors.bizError("TENANT_EXPIRED", mapOf("name" to tenant.name))
        }

        return LoginUser(userId = userId, tenantId = row.tenantId, sessionId = sid, token = token, userName = row.userName ?: "")
    }

    private data class AuthRow(val userName: String?, val status: String?, val delFlag: String?, val tenantId: Int)
    private data class TenantAuthRow(val name: String, val status: String?, val expired: Boolean)
}
