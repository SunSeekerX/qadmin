package com.qadmin.common;

// 线程级当前登录用户。请求结束必须 clear，防止线程池串号
public final class AuthHolder {

  private static final ThreadLocal<LoginUser> HOLDER = new ThreadLocal<>();

  private AuthHolder() {}

  public static void set(LoginUser user) { HOLDER.set(user); }

  public static LoginUser get() { return HOLDER.get(); }

  public static void clear() { HOLDER.remove(); }

  // 当前用户 id，未登录返回 null
  public static Integer userId() {
    LoginUser u = HOLDER.get();
    return u == null ? null : u.getUserId();
  }

  // 当前用户名，未登录返回空串（用于审计列填充）
  public static String userName() {
    LoginUser u = HOLDER.get();
    return u == null || u.getUserName() == null ? "" : u.getUserName();
  }
}
