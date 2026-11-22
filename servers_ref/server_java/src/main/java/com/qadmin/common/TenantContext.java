package com.qadmin.common;

// 线程级当前租户号（对齐 NestJS tenant_context.ts）
// 由 TenantInterceptor 从 tenant-id 头解析，或鉴权后取 token.tenantId；MyBatis-Plus 租户插件据此横切
// 0 = 系统租户（平台超管），忽略隔离
public final class TenantContext {

  private static final ThreadLocal<Integer> HOLDER = new ThreadLocal<>();
  // 平台超管/系统级操作时临时忽略租户过滤
  private static final ThreadLocal<Boolean> IGNORE = new ThreadLocal<>();
  // 请求声明的租户（tenant-id 头 / 域名解析）：TenantInterceptor 前置写入，鉴权后由 TenantSecurityInterceptor 与 JWT 做一致性校验
  private static final ThreadLocal<Integer> HEADER = new ThreadLocal<>();

  private TenantContext() {}

  public static void set(Integer tenantId) { HOLDER.set(tenantId); }

  public static Integer get() { return HOLDER.get(); }

  public static void setIgnore(boolean ignore) { IGNORE.set(ignore); }

  public static boolean isIgnore() { return Boolean.TRUE.equals(IGNORE.get()); }

  // 请求声明的租户号（header/域名），无则 null
  public static void setHeaderTenantId(Integer tenantId) { HEADER.set(tenantId); }

  public static Integer getHeaderTenantId() { return HEADER.get(); }

  public static <T> T runWithTenant(Integer tenantId, java.util.concurrent.Callable<T> fn) {
    Integer oldTid = HOLDER.get();
    Boolean oldIgnore = IGNORE.get();
    try {
      HOLDER.set(tenantId);
      IGNORE.set(false);
      return fn.call();
    } catch (Exception e) {
      throw new RuntimeException(e);
    } finally {
      if (oldTid == null) HOLDER.remove(); else HOLDER.set(oldTid);
      if (oldIgnore == null) IGNORE.remove(); else IGNORE.set(oldIgnore);
    }
  }

  public static void runIgnore(Runnable fn) {
    Integer oldTid = HOLDER.get();
    Boolean oldIgnore = IGNORE.get();
    try {
      IGNORE.set(true);
      fn.run();
    } finally {
      if (oldTid == null) HOLDER.remove(); else HOLDER.set(oldTid);
      if (oldIgnore == null) IGNORE.remove(); else IGNORE.set(oldIgnore);
    }
  }

  public static <T> T runIgnore(java.util.concurrent.Callable<T> fn) {
    Boolean oldIgnore = IGNORE.get();
    try {
      IGNORE.set(true);
      return fn.call();
    } catch (RuntimeException e) {
      throw e;
    } catch (Exception e) {
      throw new RuntimeException(e);
    } finally {
      if (oldIgnore == null) IGNORE.remove(); else IGNORE.set(oldIgnore);
    }
  }

  public static void clear() {
    HOLDER.remove();
    IGNORE.remove();
    HEADER.remove();
  }
}
