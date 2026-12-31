package com.qadmin.common;

import java.util.Set;

// 当前请求的登录态（由 JwtAuthInterceptor 校验后注入 AuthHolder）
public class LoginUser {

  private Integer userId;
  private String userName;
  private String nickName;
  private Integer deptId;
  private String deptName;
  private Integer tenantId;
  private String token;
  private String sessionId;
  private long idleExpireAt;
  private long maxExpireAt;
  private Set<String> permissions;
  private Set<String> roleKeys;

  public Integer getUserId() { return userId; }
  public void setUserId(Integer v) { this.userId = v; }

  public String getUserName() { return userName; }
  public void setUserName(String v) { this.userName = v; }

  public String getNickName() { return nickName; }
  public void setNickName(String v) { this.nickName = v; }

  public Integer getDeptId() { return deptId; }
  public void setDeptId(Integer v) { this.deptId = v; }

  public String getDeptName() { return deptName; }
  public void setDeptName(String v) { this.deptName = v; }

  public Integer getTenantId() { return tenantId; }
  public void setTenantId(Integer v) { this.tenantId = v; }

  public String getToken() { return token; }
  public void setToken(String v) { this.token = v; }

  public String getSessionId() { return sessionId; }
  public void setSessionId(String v) { this.sessionId = v; }

  public long getIdleExpireAt() { return idleExpireAt; }
  public void setIdleExpireAt(long v) { this.idleExpireAt = v; }

  public long getMaxExpireAt() { return maxExpireAt; }
  public void setMaxExpireAt(long v) { this.maxExpireAt = v; }

  public Set<String> getPermissions() { return permissions; }
  public void setPermissions(Set<String> v) { this.permissions = v; }

  public Set<String> getRoleKeys() { return roleKeys; }
  public void setRoleKeys(Set<String> v) { this.roleKeys = v; }

  // 超管：拥有 admin 角色或 *:*:* 权限
  public boolean isSuperAdmin() {
    if (roleKeys != null && roleKeys.contains("admin")) return true;
    return permissions != null && permissions.contains("*:*:*");
  }
}
