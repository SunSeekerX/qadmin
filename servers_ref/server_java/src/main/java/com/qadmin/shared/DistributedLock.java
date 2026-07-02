package com.qadmin.shared;

import java.security.SecureRandom;
import java.util.List;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// 分布式锁：SET NX PX 抢锁 + Lua 续租/释放（协议与 NestJS/Go 一致）
// withLock：抢到才执行 fn，期间每 ttl/3 续租一次，结束释放；抢不到静默返回 false（不重试）
@Service
public class DistributedLock {

  private static final Logger log = LoggerFactory.getLogger(DistributedLock.class);
  private static final SecureRandom RANDOM = new SecureRandom();

  private final RedisService redis;

  public DistributedLock(RedisService redis) {
    this.redis = redis;
  }

  // 16 随机字节 hex = 32 小写字符（与三端一致）
  private String genToken() {
    byte[] bytes = new byte[16];
    RANDOM.nextBytes(bytes);
    StringBuilder sb = new StringBuilder(32);
    for (byte b : bytes) sb.append(Character.forDigit((b >> 4) & 0xF, 16)).append(Character.forDigit(b & 0xF, 16));
    return sb.toString();
  }

  public String tryAcquire(String key, long ttlMs) {
    String token = genToken();
    return redis.setNxPx(key, token, ttlMs) ? token : null;
  }

  public boolean renew(String key, String token, long ttlMs) {
    Long r = redis.evalLong(LuaScripts.LOCK_RENEW, List.of(key), token, String.valueOf(ttlMs));
    return r != null && r == 1L;
  }

  public boolean release(String key, String token) {
    Long r = redis.evalLong(LuaScripts.LOCK_RELEASE, List.of(key), token);
    return r != null && r == 1L;
  }

  // 抢到锁则执行 fn 并在后台续租，结束释放；返回是否执行了 fn
  public boolean withLock(String key, long ttlMs, Runnable fn) {
    String token = tryAcquire(key, ttlMs);
    if (token == null) return false;

    long renewIntervalMs = Math.max(ttlMs / 3, 1000);
    volatileFlag flag = new volatileFlag();
    Thread renewer = new Thread(() -> {
      while (!flag.done) {
        try {
          Thread.sleep(renewIntervalMs);
        } catch (InterruptedException e) {
          Thread.currentThread().interrupt();
          return;
        }
        if (flag.done) return;
        try {
          if (!renew(key, token, ttlMs)) {
            log.warn("[lock] 续租失败(锁已不属于本实例) key={}", key);
            return;
          }
        } catch (Exception e) {
          log.error("[lock] 续租异常 key={}", key, e);
        }
      }
    }, "lock-renew-" + key);
    renewer.setDaemon(true);
    renewer.start();

    try {
      fn.run();
      return true;
    } finally {
      flag.done = true;
      renewer.interrupt();
      try {
        release(key, token);
      } catch (Exception e) {
        log.error("[lock] 释放异常 key={}", key, e);
      }
    }
  }

  private static final class volatileFlag {
    volatile boolean done = false;
  }
}
