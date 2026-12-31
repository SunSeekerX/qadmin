package com.qadmin.shared;

import java.util.ArrayList;
import java.util.List;

// 登录、HTTP/SSE 鉴权及撤销共用同一组 key。旧 Set 只读，不随新设备续期。
public final class AdminSessions {
  private AdminSessions() {}

  private static List<String> keys(int uid, String sid) {
    return List.of(SysRedisKeys.adminToken(uid), SysRedisKeys.adminSessionToken(uid, sid),
        SysRedisKeys.adminTokens(uid), sid == null ? SysRedisKeys.adminOnline(uid) : SysRedisKeys.adminOnlineSession(uid, sid));
  }

  // 返回实际到期时间（毫秒），0 已下线，-1 密码版本变更。
  public static long touch(RedisService redis, JwtUtil.Payload p, String token) {
    var keys = new ArrayList<>(keys(p.userId, p.sid));
    keys.add(SysRedisKeys.adminVersion(p.userId));
    keys.addAll(SysRedisKeys.adminCacheKeys(p.userId));
    return redis.evalLong(TOUCH, keys, token, String.valueOf(p.idle == null ? 0 : p.idle),
        String.valueOf(p.exp * 1000), String.valueOf(p.pv), String.valueOf(System.currentTimeMillis()));
  }

  public static void revoke(RedisService redis, int uid, String sid, String token) {
    redis.evalLong(REVOKE, keys(uid, sid), token);
  }

  public static void writeOnline(RedisService redis, int uid, String sid, String token, String onlineKey, String json) {
    redis.evalLong(ONLINE, List.of(SysRedisKeys.adminToken(uid), SysRedisKeys.adminSessionToken(uid, sid), onlineKey),
        token, json);
  }

  private static final String TOUCH = """
      local idle = tonumber(ARGV[2]) * 1000
      local key = KEYS[1]
      if redis.call('GET', key) ~= ARGV[1] then
        if idle > 0 and redis.call('GET', KEYS[2]) == ARGV[1] then
          key = KEYS[2]
        elseif idle == 0 and redis.call('SISMEMBER', KEYS[3], ARGV[1]) == 1 then
          key = KEYS[3]
        else
          return 0
        end
      end
      if redis.call('GET', KEYS[5]) ~= ARGV[4] then return -1 end
      local now = tonumber(ARGV[5])
      local remaining = tonumber(ARGV[3]) - now
      if remaining <= 0 then return 0 end
      local ttl = redis.call('PTTL', key)
      if ttl == -1 then ttl = remaining end
      if ttl <= 0 then return 0 end
      local target = math.min(idle, remaining)
      local step = math.min(3600000, math.floor(idle / 3))
      if target > ttl and idle - ttl >= step then
        redis.call('PEXPIRE', key, target)
        redis.call('PEXPIRE', KEYS[4], target)
        for i = 6, #KEYS do
          local old = redis.call('PTTL', KEYS[i])
          if old >= 0 and old < target then redis.call('PEXPIRE', KEYS[i], target) end
        end
        ttl = target
      end
      return now + math.min(ttl, remaining)
      """;

  public static final String CACHE = """
      local target = tonumber(ARGV[1]) * 1000
      for i, key in ipairs(KEYS) do
        local ttl = redis.call('PTTL', key)
        if ttl == -1 then
          redis.call('SET', key, ARGV[i+1])
        else
          redis.call('SET', key, ARGV[i+1], 'PX', math.max(ttl, target))
        end
      end
      return 1
      """;

  private static final String ONLINE = """
      local key = KEYS[1]
      if redis.call('GET', key) ~= ARGV[1] then
        key = KEYS[2]
        if redis.call('GET', key) ~= ARGV[1] then return 0 end
      end
      local ttl = redis.call('PTTL', key)
      if ttl <= 0 then return 0 end
      redis.call('SET', KEYS[3], ARGV[2], 'PX', ttl)
      return 1
      """;

  private static final String REVOKE = """
      local removed = redis.call('SREM', KEYS[3], ARGV[1])
      for i = 1, 2 do
        if redis.call('GET', KEYS[i]) == ARGV[1] then
          removed = removed + redis.call('DEL', KEYS[i])
        end
      end
      if removed > 0 then redis.call('DEL', KEYS[4]) end
      return removed
      """;
}
