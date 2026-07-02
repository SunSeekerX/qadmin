package com.qadmin.shared;

// 分布式锁 Lua（与 NestJS server/src/shared/lua_scripts.ts 逐字节一致，含换行缩进）
// 跨端靠 GET==ARGV[1] 比对 token，脚本必须完全相同
public final class LuaScripts {

  private LuaScripts() {}

  // 续租：compare-and-pexpire，KEYS=[lockKey] ARGV=[token, ttlMs] 返回 1/0
  public static final String LOCK_RENEW =
      "if redis.call('GET', KEYS[1]) == ARGV[1] then\n" +
      "  redis.call('PEXPIRE', KEYS[1], tonumber(ARGV[2]))\n" +
      "  return 1\n" +
      "end\n" +
      "return 0";

  // 释放：compare-and-del，KEYS=[lockKey] ARGV=[token] 返回 1/0
  public static final String LOCK_RELEASE =
      "if redis.call('GET', KEYS[1]) == ARGV[1] then\n" +
      "  redis.call('DEL', KEYS[1])\n" +
      "  return 1\n" +
      "end\n" +
      "return 0";
}
