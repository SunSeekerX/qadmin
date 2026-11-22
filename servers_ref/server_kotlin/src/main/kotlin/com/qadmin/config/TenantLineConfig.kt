package com.qadmin.config

import com.baomidou.mybatisplus.extension.plugins.handler.TenantLineHandler
import com.qadmin.common.TenantContext
import net.sf.jsqlparser.expression.Expression
import net.sf.jsqlparser.expression.LongValue

// 多租户行级隔离 handler（对齐 NestJS tenant_repository.tenantWhere + tenant.subscriber）。
// 仅对 5 张隔离表（继承 NestJS TenantBaseEntity 的 sys_user/role/dept/post/notice）自动追加 tenant_id 条件。
// 无登录上下文（登录/cron/公开端点）时跳过过滤，等价 NestJS getTenantId()===undefined 的退化分支。
// SQL 层过滤强于 NestJS 半自动 helper：跨租户行根本不出库，无需 afterLoad 兜底。
object TenantLineConfig {

    // 受隔离的表名（逐字对齐 init.sql / 实体 @TableName）。中间表(sys_user_role 等)与租户注册表(sys_tenant)不在内。
    private val ISOLATED_TABLES = setOf("sys_user", "sys_role", "sys_dept", "sys_post", "sys_notice")
    private val PROXY_TABLES = setOf("biz_proxy", "biz_proxy_group", "biz_proxy_group_rel", "biz_proxy_config")

    val handler: TenantLineHandler = object : TenantLineHandler {
        // 当前租户号表达式（仅在 ignoreTable=false 时被调用）
        override fun getTenantId(): Expression = LongValue(TenantContext.requireTenantId().toLong())

        override fun getTenantIdColumn(): String = "tenant_id"

        // 跳过条件：非隔离表，或无登录上下文（登录/cron/公开请求无 tenant 上下文，退化为不隔离）
        override fun ignoreTable(tableName: String?): Boolean {
            val table = tableName?.lowercase()?.replace("`", "") ?: return true
            if (TenantContext.isIgnore()) return true
            if (table in PROXY_TABLES) return false
            if (table !in ISOLATED_TABLES) return true
            return TenantContext.getTenantId() == null
        }
    }
}
