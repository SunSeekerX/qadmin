package com.qadmin.common.anno;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

// 角色校验（对齐 NestJS @RequiresRoles / Go RequiresRoles）
// 需拥有指定角色 key（如 admin）才放行；DB 行浏览=全库读含凭据表，锁超管(@RequiresRoles("admin"))
@Target(ElementType.METHOD)
@Retention(RetentionPolicy.RUNTIME)
public @interface RequiresRoles {

  String[] value();
}
