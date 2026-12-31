package com.qadmin.modules.monitor.server;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.ApiException;
import com.qadmin.shared.RedisService;
import com.qadmin.shared.SysRedisKeys;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.data.redis.connection.DataType;
import org.springframework.stereotype.Service;

// 缓存监控服务（getNames/getKeys/getValue/clearCacheName/clearCacheKey/clearCacheAll）
// 对齐 NestJS mon_cache + server_go monitor_handler：cacheName 为完整 key 前缀，SCAN 模式 = cacheName:*
// 仅覆盖 qadmin:admin/captcha/sys 应用缓存与登录态；排除 workers/lock/cron 等运行态协同 key（清了破坏多后端协同）
@Service
public class CacheService {

  private static final Logger log = LoggerFactory.getLogger(CacheService.class);

  private static final String ADMIN_PREFIX = "qadmin:admin:";
  private static final String CAPTCHA_PREFIX = "qadmin:captcha:";
  private static final String SYS_PREFIX = "qadmin:sys:";

  // 可监控缓存类别：cacheName=完整 key 前缀 → 备注（逐字对齐 NestJS cacheList）
  private static final Map<String, String> CACHE_LIST = new LinkedHashMap<>();
  static {
    CACHE_LIST.put("qadmin:captcha", "验证码");
    CACHE_LIST.put("qadmin:admin:token", "用户Token");
    CACHE_LIST.put("qadmin:admin:tokens", "用户多会话Token");
    CACHE_LIST.put("qadmin:admin:version", "Token版本号");
    CACHE_LIST.put("qadmin:admin:name", "用户名缓存");
    CACHE_LIST.put("qadmin:admin:nick_name", "昵称缓存");
    CACHE_LIST.put("qadmin:admin:dept_id", "部门ID缓存");
    CACHE_LIST.put("qadmin:admin:dept_name", "部门名缓存");
    CACHE_LIST.put("qadmin:admin:permissions", "用户权限");
    CACHE_LIST.put("qadmin:admin:role_keys", "角色标识");
    CACHE_LIST.put("qadmin:admin:roles", "用户角色");
    CACHE_LIST.put("qadmin:admin:online", "在线用户");
    CACHE_LIST.put("qadmin:admin:login_attempts", "登录失败计数");
    CACHE_LIST.put("qadmin:sys:config", "系统配置缓存");
    CACHE_LIST.put("qadmin:sys:dict", "系统字典缓存");
  }

  private final RedisService redis;
  private final ObjectMapper mapper;

  public CacheService(RedisService redis, ObjectMapper mapper) {
    this.redis = redis;
    this.mapper = mapper;
  }

  // GET /monitor/cache/getNames：可监控缓存类别列表
  public List<Map<String, Object>> getNames() {
    List<Map<String, Object>> names = new ArrayList<>();
    for (Map.Entry<String, String> entry : CACHE_LIST.entrySet()) {
      Map<String, Object> item = new LinkedHashMap<>();
      item.put("cacheName", entry.getKey());
      item.put("remark", entry.getValue());
      names.add(item);
    }
    return names;
  }

  // GET /monitor/cache/getKeys/:cacheName：SCAN cacheName:* 去重
  public List<String> getKeys(String cacheName) {
    if (!CACHE_LIST.containsKey(cacheName)) throw new ApiException("非法缓存名");
    Set<String> keySet = new LinkedHashSet<>(redis.scan(cacheName + ":*", 200));
    return new ArrayList<>(keySet);
  }

  // GET /monitor/cache/getValue/:cacheName/*cacheKey：按类型读值
  public Map<String, Object> getValue(String cacheName, String cacheKey) {
    if (cacheName == null || cacheName.isEmpty() || cacheKey == null || cacheKey.isEmpty()) {
      throw new ApiException("参数错误");
    }
    // 安全边界：cacheName 必须是白名单类别，cacheKey 必须落在 cacheName:* 下，防越权读 workers/lock 等运行态 key
    if (!CACHE_LIST.containsKey(cacheName) || !cacheKey.startsWith(cacheName + ":")) {
      throw new ApiException("非法缓存 key");
    }
    DataType type = redis.raw().type(cacheKey);
    if (type == null || type == DataType.NONE) throw new ApiException("缓存不存在");
    String cacheValue;
    switch (type) {
      case STRING -> cacheValue = redis.get(cacheKey);
      case HASH -> cacheValue = toJson(redis.hGetAll(cacheKey));
      case LIST -> cacheValue = toJson(redis.lRange(cacheKey, 0, 99));
      case SET -> cacheValue = toJson(redis.sMembers(cacheKey));
      case ZSET -> cacheValue = toJson(redis.raw().opsForZSet().rangeWithScores(cacheKey, 0, 99));
      default -> cacheValue = type.code();
    }
    Map<String, Object> result = new LinkedHashMap<>();
    result.put("cacheName", cacheName);
    result.put("cacheKey", cacheKey);
    result.put("cacheValue", cacheValue == null ? "" : cacheValue);
    return result;
  }

  // DELETE /monitor/cache/clearCacheName/:cacheName：清该类别 cacheName:* 下所有 key
  public void clearCacheName(String cacheName) {
    if (!CACHE_LIST.containsKey(cacheName)) throw new ApiException("非法缓存名");
    redis.delete(redis.scan(cacheName + ":*", 200));
    if ("qadmin:admin:tokens".equals(cacheName)) {
      redis.delete(redis.scan(SysRedisKeys.ADMIN_SESSION_TOKEN_PREFIX + ":*", 200));
    }
  }

  // DELETE /monitor/cache/clearCacheKey/*cacheKey：cacheKey 必须落在可监控前缀下，防删运行态协同 key
  public void clearCacheKey(String cacheKey) {
    if (cacheKey == null || cacheKey.isEmpty()) return;
    if (!isMonitorableCacheKey(cacheKey)) throw new ApiException("非法缓存 key");
    redis.delete(cacheKey);
  }

  // DELETE /monitor/cache/clearCacheAll：只清登录态/配置缓存前缀，不动 workers/lock 等运行态协同 key
  // （对齐 NestJS/Go clearCacheAll 仅清白名单类别）
  public void clearCacheAll() {
    for (String pattern : List.of(ADMIN_PREFIX + "*", CAPTCHA_PREFIX + "*", SYS_PREFIX + "*")) {
      redis.delete(redis.scan(pattern, 500));
    }
  }

  // cacheKey 落在任一可监控前缀下（admin/captcha/sys），防越权删 workers/lock 等运行态 key
  private boolean isMonitorableCacheKey(String cacheKey) {
    return cacheKey.startsWith(ADMIN_PREFIX) || cacheKey.startsWith(CAPTCHA_PREFIX) || cacheKey.startsWith(SYS_PREFIX);
  }

  private String toJson(Object value) {
    try {
      return mapper.writerWithDefaultPrettyPrinter().writeValueAsString(value);
    } catch (Exception e) {
      log.warn("[cache] 序列化缓存值失败", e);
      return String.valueOf(value);
    }
  }
}
