package com.qadmin.common;

import java.util.HashSet;
import java.util.Set;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.anno.Public;
import com.qadmin.common.anno.RequiresPermissions;
import com.qadmin.common.anno.RequiresRoles;
import com.qadmin.modules.system.i18n.BizErrors;
import com.qadmin.shared.JwtUtil;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.servlet.http.HttpServletResponse;
import org.springframework.stereotype.Component;
import org.springframework.web.method.HandlerMethod;
import org.springframework.web.servlet.AsyncHandlerInterceptor;

// 鉴权 + 权限校验，逻辑对齐 NestJS guards.ts（全程读 Redis，不回源 DB）
@Component
public class AuthInterceptor implements AsyncHandlerInterceptor {

  private final JwtUtil jwt;
  private final RedisService redis;
  private final ObjectMapper mapper;

  public AuthInterceptor(JwtUtil jwt, RedisService redis, ObjectMapper mapper) {
    this.jwt = jwt;
    this.redis = redis;
    this.mapper = mapper;
  }

  @Override
  public boolean preHandle(HttpServletRequest req, HttpServletResponse resp, Object handler) {
    if (!(handler instanceof HandlerMethod hm)) return true;
    // 公开端点跳过
    if (hm.getMethodAnnotation(Public.class) != null || hm.getBeanType().isAnnotationPresent(Public.class)) {
      return true;
    }

    // 1) 取 token
    String auth = req.getHeader("Authorization");
    if (auth == null || !auth.startsWith("Bearer ")) {
      throw BizErrors.bizError("SESSION_EXPIRED");
    }
    String token = auth.substring(7);

    LoginUser user = authenticate(token);
    AuthHolder.set(user);

    // 租户上下文：系统租户(0)看全部，其余按租户隔离
    TenantContext.set(user.getTenantId());
    if (user.getTenantId() != null && user.getTenantId() == 0) {
      TenantContext.setIgnore(true);
    }

    RequiresPermissions rp = hm.getMethodAnnotation(RequiresPermissions.class);
    if (rp != null && !user.isSuperAdmin()) {
      Set<String> owned = user.getPermissions() == null ? Set.of() : user.getPermissions();
      boolean pass;
      if (rp.logical() == RequiresPermissions.Logical.AND) {
        pass = true;
        for (String need : rp.value()) if (!owned.contains(need)) { pass = false; break; }
      } else {
        pass = false;
        for (String need : rp.value()) if (owned.contains(need)) { pass = true; break; }
      }
      if (!pass) throw BizErrors.bizError("FORBIDDEN");
    }

    RequiresRoles rr = hm.getMethodAnnotation(RequiresRoles.class);
    if (rr != null) {
      Set<String> ownedRoles = user.getRoleKeys() == null ? Set.of() : user.getRoleKeys();
      for (String need : rr.value()) {
        if (!ownedRoles.contains(need)) throw BizErrors.bizError("FORBIDDEN");
      }
    }
    return true;
  }

  public LoginUser authenticate(String token) {
    // 流式连接每次发送复用相同登录校验，不设置异步线程的请求上下文。
    JwtUtil.Payload p = jwt.verify(token);
    if (p == null || p.userId == null) {
      throw BizErrors.bizError("SESSION_EXPIRED");
    }
    int uid = p.userId;

    // 3) token 在线校验：多会话 Set 或单会话 String
    boolean online = Boolean.TRUE.equals(redis.sIsMember(SysRedisKeys.adminTokens(uid), token))
        || token.equals(redis.get(SysRedisKeys.adminToken(uid)));
    if (!online) {
      throw BizErrors.bizError("SESSION_EXPIRED");
    }

    // 4) 密码版本校验
    String ver = redis.get(SysRedisKeys.adminVersion(uid));
    if (ver == null || p.pv == null || !ver.equals(String.valueOf(p.pv))) {
      throw BizErrors.bizError("USER_INFO_CHANGED");
    }

    // 5) 从 Redis 装载登录态
    String userName = redis.get(SysRedisKeys.adminUserName(uid));
    if (userName == null) {
      throw BizErrors.bizError("SESSION_EXPIRED");
    }
    LoginUser user = new LoginUser();
    user.setUserId(uid);
    user.setUserName(userName);
    user.setNickName(redis.get(SysRedisKeys.adminNickName(uid)));
    String deptIdStr = redis.get(SysRedisKeys.adminDeptId(uid));
    user.setDeptId(deptIdStr == null || deptIdStr.isEmpty() ? null : Integer.valueOf(deptIdStr));
    user.setDeptName(redis.get(SysRedisKeys.adminDeptName(uid)));
    user.setTenantId(p.tenantId == null ? 0 : p.tenantId);
    user.setToken(token);
    user.setSessionId(p.sid);
    user.setPermissions(readJsonArray(redis.get(SysRedisKeys.adminPermissions(uid))));
    user.setRoleKeys(readJsonArray(redis.get(SysRedisKeys.adminRoleKeys(uid))));
    return user;
  }

  @Override
  public void afterConcurrentHandlingStarted(HttpServletRequest req, HttpServletResponse resp, Object handler) {
    AuthHolder.clear();
    TenantContext.clear();
  }

  @Override
  public void afterCompletion(HttpServletRequest req, HttpServletResponse resp, Object handler, Exception ex) {
    AuthHolder.clear();
    TenantContext.clear();
  }

  private Set<String> readJsonArray(String json) {
    if (json == null || json.isEmpty()) return new HashSet<>();
    try {
      String[] arr = mapper.readValue(json, String[].class);
      return new HashSet<>(java.util.Arrays.asList(arr));
    } catch (Exception e) {
      return new HashSet<>();
    }
  }
}
