package com.qadmin.common.anno;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

// 数据权限注解（对齐 NestJS @DataScope / decorators.DeptOrUserAlias）
// 标在列表查询端点上，配合 DataScopeHelper 按当前用户角色 dataScope 生成 SQL 片段
// deptAlias/userAlias 为部门/用户表别名（拼 {alias}.dept_id / {alias}.user_id），留空用调用方默认
@Target(ElementType.METHOD)
@Retention(RetentionPolicy.RUNTIME)
public @interface DataScope {

  // 部门表别名（如 "d"、"dept"）
  String deptAlias() default "";

  // 用户表别名（如 "u"、"user"）
  String userAlias() default "";
}
