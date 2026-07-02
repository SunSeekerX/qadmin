package com.qadmin.common.anno;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

// 权限校验（对齐 NestJS @RequiresPermissions / Go RequiresPermissions）
// logical=OR：拥有任一权限即放行；AND：需全部。超管(admin 角色 / *:*:* 权限)绕过
@Target(ElementType.METHOD)
@Retention(RetentionPolicy.RUNTIME)
public @interface RequiresPermissions {

  String[] value();

  Logical logical() default Logical.OR;

  enum Logical { AND, OR }
}
