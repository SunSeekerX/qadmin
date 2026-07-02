package com.qadmin.security

import com.qadmin.common.ApiException
import com.qadmin.common.Public
import com.qadmin.common.UserContext
import org.aspectj.lang.JoinPoint
import org.aspectj.lang.annotation.Aspect
import org.aspectj.lang.annotation.Before
import org.aspectj.lang.reflect.MethodSignature
import org.springframework.core.annotation.Order
import org.springframework.stereotype.Component

// 平台超管守卫（对齐 NestJS PlatformAdminGuard）：仅系统租户(tenantId=0)可访问
// /system/tenant* 和 /system/tenant-package* 接口，标注 @Public 的端点跳过。
@Aspect
@Component
@Order(0)
class PlatformAdminAspect {

    @Before(
        "execution(* com.qadmin.modules.system.tenant.TenantController.*(..)) || " +
            "execution(* com.qadmin.modules.system.tenant.TenantPackageController.*(..))",
    )
    fun checkPlatformAdmin(jp: JoinPoint) {
        val method = (jp.signature as MethodSignature).method
        // 标注 @Public 的端点不需要平台超管，跳过
        if (method.isAnnotationPresent(Public::class.java)) return
        val tenantId = UserContext.get()?.tenantId ?: return
        if (tenantId != 0) throw ApiException("仅平台超级管理员可操作", 403)
    }
}
