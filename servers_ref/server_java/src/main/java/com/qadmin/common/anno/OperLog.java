package com.qadmin.common.anno;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

// 操作日志注解（对齐 NestJS @Log / decorators.LogOption）
// 标注在写操作端点上，由 OperLogInterceptor 拦截后落 oper_log 表
@Target(ElementType.METHOD)
@Retention(RetentionPolicy.RUNTIME)
public @interface OperLog {

  // 操作模块标题
  String title();

  // 业务类型（对齐 BusinessType："1"其他 "2"新增 "3"修改 "4"删除 "5"授权 "6"导出 "7"导入 "8"强退 "9"清空）
  String businessType() default BusinessType.OTHER;

  // 是否保存请求参数
  boolean isSaveRequestData() default true;

  // 是否保存响应结果
  boolean isSaveResponseData() default true;

  // 业务类型常量（对齐 NestJS BusinessTypeEnum）
  final class BusinessType {
    private BusinessType() {}
    public static final String OTHER = "1";
    public static final String INSERT = "2";
    public static final String UPDATE = "3";
    public static final String DELETE = "4";
    public static final String GRANT = "5";
    public static final String EXPORT = "6";
    public static final String IMPORT = "7";
    public static final String FORCE = "8";
    public static final String CLEAN = "9";
  }
}
