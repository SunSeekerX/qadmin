package com.qadmin.common

// 控制器/方法级元数据注解，对齐 NestJS decorators.ts

// 公开接口：跳过 JWT 鉴权与角色权限校验
@Target(AnnotationTarget.FUNCTION, AnnotationTarget.CLASS)
@Retention(AnnotationRetention.RUNTIME)
annotation class Public

// 原样返回：跳过统一响应封装（文件流/SSE 等）
@Target(AnnotationTarget.FUNCTION, AnnotationTarget.CLASS)
@Retention(AnnotationRetention.RUNTIME)
annotation class Keep

// 接口权限：命中任一(OR)或全部(AND)权限标识；超管(* :* :*)放行
@Target(AnnotationTarget.FUNCTION)
@Retention(AnnotationRetention.RUNTIME)
annotation class RequiresPermissions(val value: Array<String>, val logical: Logical = Logical.OR)

// 角色校验：命中任一(OR)或全部(AND)角色 key；admin 放行
@Target(AnnotationTarget.FUNCTION)
@Retention(AnnotationRetention.RUNTIME)
annotation class RequiresRoles(val value: Array<String>, val logical: Logical = Logical.OR)

// 数据权限：按当前用户角色 dataScope 注入 SQL 片段（deptAlias/userAlias 为表别名）
@Target(AnnotationTarget.FUNCTION)
@Retention(AnnotationRetention.RUNTIME)
annotation class DataScope(val deptAlias: String = "dept", val userAlias: String = "user")

// 操作日志：记录到 oper_log
@Target(AnnotationTarget.FUNCTION)
@Retention(AnnotationRetention.RUNTIME)
annotation class Log(
    val title: String,
    val businessType: String,
    val saveRequestData: Boolean = true,
    val saveResponseData: Boolean = false,
)

// 防重复提交：interval 秒内同一用户同一 URL 拒绝重复请求
@Target(AnnotationTarget.FUNCTION)
@Retention(AnnotationRetention.RUNTIME)
annotation class RepeatSubmit(val interval: Int = 5, val message: String = "请求过于频繁，请稍后再试")
