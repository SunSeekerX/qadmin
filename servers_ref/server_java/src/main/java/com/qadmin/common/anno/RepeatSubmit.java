package com.qadmin.common.anno;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

// 防重复提交注解（对齐 NestJS @RepeatSubmit / guards.ts RepeatSubmitGuard）
// 标在写操作端点上，interval 秒内同一用户对同一 method+uri 的重复请求被拒
@Target(ElementType.METHOD)
@Retention(RetentionPolicy.RUNTIME)
public @interface RepeatSubmit {

  // 时间窗口（秒），默认 5s
  int interval() default 5;
}
