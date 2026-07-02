package com.qadmin.shared;

import java.time.Duration;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

import org.springframework.data.redis.connection.RedisStringCommands;
import org.springframework.data.redis.core.Cursor;
import org.springframework.data.redis.core.ScanOptions;
import org.springframework.data.redis.core.StringRedisTemplate;
import org.springframework.data.redis.core.types.Expiration;
import org.springframework.data.redis.core.script.RedisScript;
import org.springframework.stereotype.Service;

// 裸字符串 Redis 操作封装：所有 key/value 不经任何序列化包装，保证与 NestJS/Go/Rust 互通
@Service
public class RedisService {

  private final StringRedisTemplate redis;

  public RedisService(StringRedisTemplate redis) {
    this.redis = redis;
  }

  public StringRedisTemplate raw() { return redis; }

  // ===== String =====
  public String get(String key) { return redis.opsForValue().get(key); }

  public void set(String key, String value) { redis.opsForValue().set(key, value); }

  public void setEx(String key, String value, Duration ttl) { redis.opsForValue().set(key, value, ttl); }

  // SET key value NX PX <ttlMs>，成功返回 true（分布式锁/版本初始化用）
  public boolean setNxPx(String key, String value, long ttlMs) {
    Boolean ok = redis.execute((org.springframework.data.redis.core.RedisCallback<Boolean>) conn ->
        conn.stringCommands().set(
            redis.getStringSerializer().serialize(key),
            redis.getStringSerializer().serialize(value),
            Expiration.milliseconds(ttlMs),
            RedisStringCommands.SetOption.SET_IF_ABSENT));
    return Boolean.TRUE.equals(ok);
  }

  public Boolean delete(String key) { return redis.delete(key); }

  public void delete(List<String> keys) { if (keys != null && !keys.isEmpty()) redis.delete(keys); }

  public Boolean hasKey(String key) { return redis.hasKey(key); }

  public Long incr(String key) { return redis.opsForValue().increment(key); }

  // Pub/Sub 发布（裸字符串载荷，与 NestJS/Go/Rust 互通）
  public void publish(String channel, String message) { redis.convertAndSend(channel, message); }

  public Boolean expire(String key, Duration ttl) { return redis.expire(key, ttl); }

  public Long getExpireSeconds(String key) { return redis.getExpire(key); }

  // ===== Hash =====
  public void hSet(String key, String field, String value) { redis.opsForHash().put(key, field, value); }

  public Object hGet(String key, String field) { return redis.opsForHash().get(key, field); }

  public Map<Object, Object> hGetAll(String key) { return redis.opsForHash().entries(key); }

  public void hDel(String key, String field) { redis.opsForHash().delete(key, field); }

  // ===== Set =====
  public Long sAdd(String key, String member) { return redis.opsForSet().add(key, member); }

  public Long sRem(String key, String member) { return redis.opsForSet().remove(key, member); }

  public Boolean sIsMember(String key, String member) { return redis.opsForSet().isMember(key, member); }

  public java.util.Set<String> sMembers(String key) { return redis.opsForSet().members(key); }

  // ===== List =====
  public Long lPush(String key, String value) { return redis.opsForList().leftPush(key, value); }

  public void lTrim(String key, long start, long end) { redis.opsForList().trim(key, start, end); }

  public List<String> lRange(String key, long start, long end) { return redis.opsForList().range(key, start, end); }

  // ===== SCAN（禁用 KEYS）=====
  public List<String> scan(String pattern, int count) {
    List<String> result = new ArrayList<>();
    ScanOptions options = ScanOptions.scanOptions().match(pattern).count(count).build();
    try (Cursor<String> cursor = redis.scan(options)) {
      while (cursor.hasNext()) result.add(cursor.next());
    }
    return result;
  }

  public Long dbSize() { return redis.execute(org.springframework.data.redis.connection.RedisServerCommands::dbSize); }

  // ===== Lua =====
  public Long evalLong(String script, List<String> keys, Object... args) {
    return redis.execute(RedisScript.of(script, Long.class), keys, args);
  }
}
