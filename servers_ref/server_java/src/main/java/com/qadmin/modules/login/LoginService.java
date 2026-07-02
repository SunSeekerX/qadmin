package com.qadmin.modules.login;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.IpUtil;
import com.qadmin.common.TenantContext;
import com.qadmin.config.AppProperties;
import com.qadmin.modules.monitor.log.LogService;
import com.qadmin.modules.system.auth.AuthService;
import com.qadmin.modules.system.i18n.BizErrors;
import com.qadmin.modules.system.menu.MenuService;
import com.qadmin.modules.system.menu.dto.Router;
import com.qadmin.modules.system.role.entity.Role;
import com.qadmin.modules.system.tenant.TenantService;
import com.qadmin.modules.system.user.UserService;
import com.qadmin.modules.system.user.entity.User;
import com.qadmin.shared.JwtUtil;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import jakarta.servlet.http.HttpServletRequest;
import org.springframework.data.redis.core.script.RedisScript;
import org.springframework.stereotype.Service;

// 登录领域服务（严格对齐 NestJS login.service.ts 流程）
@Service
public class LoginService {

  // 原子化版本号：SET NX 写 1，再 GET 取当前值（首次=1，后续读不覆盖）。与 NestJS 逐字一致
  private static final String VERSION_LUA =
      "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])";

  private final RedisService redis;
  private final JwtUtil jwt;
  private final UserService userService;
  private final MenuService menuService;
  private final LogService logService;
  private final AuthService authService;
  private final TenantService tenantService;
  private final AppProperties props;
  private final ObjectMapper mapper;

  public LoginService(RedisService redis, JwtUtil jwt, UserService userService, MenuService menuService,
                      LogService logService, AuthService authService, TenantService tenantService,
                      AppProperties props, ObjectMapper mapper) {
    this.redis = redis;
    this.jwt = jwt;
    this.userService = userService;
    this.menuService = menuService;
    this.logService = logService;
    this.authService = authService;
    this.tenantService = tenantService;
    this.props = props;
    this.mapper = mapper;
  }

  // 社交登录发放令牌（对齐 issueTokenForSocial）：租户号取自被绑定用户真实归属，不信任客户端 tenant-id 头
  // 租户未启用 → 直接发令牌；启用 → 忽略租户过滤查鉴权行，校验删除/停用，再在用户真实租户上下文内签发
  public Map<String, String> issueTokenForSocial(HttpServletRequest request, int userId) {
    if (!props.isTenantEnable()) return issueToken(request, userId);
    try {
      // 忽略当前请求租户过滤，按 userId 全局查真实租户与状态
      TenantContext.setIgnore(true);
      Map<String, Object> authRow = userService.findAuthRow(userId);
      if (authRow == null || !"0".equals(String.valueOf(authRow.get("delFlag")))) throw BizErrors.bizError("USER_NOT_EXIST");
      if (!"0".equals(String.valueOf(authRow.get("status")))) throw BizErrors.bizError("USER_DISABLED");
      Object tenantIdObj = authRow.get("tenantId");
      int tenantId = tenantIdObj == null ? 0 : ((Number) tenantIdObj).intValue();
      // 校验租户存在/未停用/未过期（与账号密码登录 LocalStrategy 一致），停用过期禁止社交登录拿 JWT
      tenantService.validTenant(tenantId);
      // 在用户真实租户上下文内签发，保证 JWT tenantId 与 DB 一致，下一跳 validateToken 不判死
      TenantContext.set(tenantId);
      if (tenantId == 0) TenantContext.setIgnore(true);
      else TenantContext.setIgnore(false);
      return issueToken(request, userId);
    } finally {
      TenantContext.clear();
    }
  }

  // 发放登录令牌（对齐 issueToken）
  public Map<String, String> issueToken(HttpServletRequest request, int userId) {
    String ip = IpUtil.getReqIp(request);
    // 登录成功清失败次数
    authService.resetLoginAttempts(ip);

    String sessionId = UUID.randomUUID().toString().replace("-", "").substring(0, 12);

    // 租户号取自请求上下文（LocalAuth 已校验存在），落进 JWT 供后续越权校验
    Integer tenantId = TenantContext.get();
    if (tenantId == null) tenantId = 0;

    // 原子化版本号
    String versionKey = SysRedisKeys.adminVersion(userId);
    String versionStr = redis.raw().execute(RedisScript.of(VERSION_LUA, String.class), List.of(versionKey), "1");
    int currentVersion = versionStr == null ? 1 : Integer.parseInt(versionStr);

    long ttlSeconds = props.getTokenPeriod();
    String jwtSign = jwt.sign(userId, currentVersion, sessionId, tenantId, ttlSeconds);

    // 判多会话/demo
    User userInfo = userService.findById(userId);
    boolean multi = (userInfo != null && userInfo.getAllowMultiSession() != null && userInfo.getAllowMultiSession() == 1)
        || props.isDemoEnv();
    java.time.Duration ttl = java.time.Duration.ofSeconds(ttlSeconds);
    if (multi) {
      // 多会话：清残留单会话 key，用 Set 存多个 token
      clearUserOnlineSessions(userId);
      redis.delete(SysRedisKeys.adminToken(userId));
      String tokensKey = SysRedisKeys.adminTokens(userId);
      redis.sAdd(tokensKey, jwtSign);
      redis.expire(tokensKey, ttl);
    } else {
      // 单会话：覆盖旧 token，清旧 online session
      clearUserOnlineSessions(userId);
      redis.setEx(SysRedisKeys.adminToken(userId), jwtSign, ttl);
    }

    // token 存储完成后加载权限缓存
    Map<String, Object> info = getInfoAndCache(userId, ttl);

    // 写在线 session + 登录日志（成功）
    String username = userInfo != null ? userInfo.getUserName() : null;
    String deptName = (String) info.get("_deptName");
    logService.addLogininfor(request, username, "登录成功", true, userId, deptName, sessionId, jwtSign);

    return Map.of("token", jwtSign);
  }

  // 加载用户信息/权限/角色到 Redis 缓存并返回 {permissions, roles(roleKey数组), user, _deptName}
  // AuthInterceptor 后续读这些 key 还原登录态，key 与值格式必须与 NestJS 完全一致
  private Map<String, Object> getInfoAndCache(int userId, java.time.Duration ttl) {
    // 忽略租户读本人（findOneUserAllById 内部已忽略租户）
    User user = userService.findOneUserAllById(userId);
    if (user == null) throw BizErrors.bizError("USER_INFO_CHANGED");
    String deptId = user.getDept() != null ? String.valueOf(user.getDept().getDeptId()) : "";
    String deptName = user.getDept() != null ? user.getDept().getDeptName() : "";
    List<Role> roles = user.getRoles() == null ? new ArrayList<>() : user.getRoles();
    List<String> roleKeys = new ArrayList<>();
    for (Role r : roles) roleKeys.add(r.getRoleKey());

    List<String> permissions = computePermissions(roleKeys, roles);

    try {
      redis.setEx(SysRedisKeys.adminUserName(userId), user.getUserName(), ttl);
      redis.setEx(SysRedisKeys.adminNickName(userId), user.getNickName(), ttl);
      redis.setEx(SysRedisKeys.adminDeptId(userId), deptId, ttl);
      redis.setEx(SysRedisKeys.adminDeptName(userId), deptName, ttl);
      redis.setEx(SysRedisKeys.adminPermissions(userId), mapper.writeValueAsString(permissions), ttl);
      redis.setEx(SysRedisKeys.adminRoleKeys(userId), mapper.writeValueAsString(roleKeys), ttl);
      redis.setEx(SysRedisKeys.adminRoles(userId), mapper.writeValueAsString(roles), ttl);
    } catch (Exception e) {
      throw new RuntimeException("写登录态缓存失败", e);
    }
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("permissions", permissions);
    result.put("roles", roleKeys);
    result.put("user", user);
    result.put("_deptName", deptName);
    return result;
  }

  // 权限标识：admin 角色 → ['*:*:*']，否则按角色查菜单 perms（对齐 getInfo 逻辑）
  private List<String> computePermissions(List<String> roleKeys, List<Role> roles) {
    if (roleKeys.isEmpty()) return new ArrayList<>();
    if (roleKeys.contains("admin")) {
      List<String> all = new ArrayList<>();
      all.add("*:*:*");
      return all;
    }
    List<Integer> roleIds = new ArrayList<>();
    for (Role r : roles) roleIds.add(r.getRoleId());
    return menuService.getAllPermissionsByRoles(roleIds);
  }

  // getInfo：返回 {permissions, roles(roleKey 数组), user}，并刷新缓存（对齐 getInfo）
  public Map<String, Object> getInfo(int userId) {
    java.time.Duration ttl = java.time.Duration.ofSeconds(props.getTokenPeriod());
    Map<String, Object> info = getInfoAndCache(userId, ttl);
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("permissions", info.get("permissions"));
    result.put("roles", info.get("roles"));
    result.put("user", info.get("user"));
    return result;
  }

  // 当前用户菜单路由（对齐 getRouterByUser）
  public List<Router> getRouterByUser(int userId) {
    User user = userService.findOneUserAllById(userId);
    if (user == null) return new ArrayList<>();
    List<Role> roles = user.getRoles() == null ? new ArrayList<>() : user.getRoles();
    boolean isAdmin = false;
    List<Integer> roleIds = new ArrayList<>();
    for (Role r : roles) {
      if ("admin".equals(r.getRoleKey())) isAdmin = true;
      roleIds.add(r.getRoleId());
    }
    if (!isAdmin && roleIds.isEmpty()) return new ArrayList<>();
    return menuService.getMenuList(isAdmin, roleIds);
  }

  // 退出登录（对齐 logout）：校验 token → 移除 Set/单 token → 按 jwtToken 精确删在线 session
  public void logout(String token) {
    try {
      JwtUtil.Payload payload = jwt.parse(token, true);
      if (payload == null || payload.userId == null) return;
      int userId = payload.userId;

      // 先尝试从多会话 Set 移除
      Long removed = redis.sRem(SysRedisKeys.adminTokens(userId), token);
      if (removed == null || removed == 0L) {
        // 单会话：命中才删
        String stored = redis.get(SysRedisKeys.adminToken(userId));
        if (token.equals(stored)) redis.delete(SysRedisKeys.adminToken(userId));
      }

      // 只清当前 token 对应的 online session（SCAN 后按 jwtToken 精确删）
      List<String> keys = redis.scan(SysRedisKeys.adminOnlineUserPattern(userId), 50);
      for (String k : keys) {
        String json = redis.get(k);
        if (json == null) continue;
        try {
          Map<?, ?> online = mapper.readValue(json, Map.class);
          if (token.equals(online.get("jwtToken"))) {
            redis.delete(k);
            break;
          }
        } catch (Exception e) {
          // 单条解析失败忽略，继续扫描
        }
      }
      // 兼容旧格式单键
      redis.delete(SysRedisKeys.adminOnline(userId));
    } catch (Exception e) {
      // logout 容错：解析/清理失败不抛（对齐 NestJS try/catch）
    }
  }

  // 清某用户全部在线 session key（兼容旧单键 + session 粒度）。对齐 clearUserOnlineSessions
  private void clearUserOnlineSessions(int userId) {
    redis.delete(SysRedisKeys.adminOnline(userId));
    List<String> keys = redis.scan(SysRedisKeys.adminOnlineUserPattern(userId), 50);
    redis.delete(keys);
  }
}
