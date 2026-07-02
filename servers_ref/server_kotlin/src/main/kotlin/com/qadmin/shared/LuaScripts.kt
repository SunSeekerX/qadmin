package com.qadmin.shared

// 共享 Lua 脚本 —— 与 NestJS(server/src/shared/lua_scripts.ts)/Go/Rust 逐字符一致。
// 跨语言共用同一锁结构，禁止改动脚本内容，否则四端锁互斥失效。
object LuaScripts {

    // 锁续租: compare-and-pexpire  KEYS[lock] ARGV[token, ttlMs]  → 1 成功 / 0 非自己的锁
    const val LOCK_RENEW = """
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('PEXPIRE', KEYS[1], tonumber(ARGV[2]))
  return 1
end
return 0
"""

    // 锁释放: compare-and-del  KEYS[lock] ARGV[token]  → 1 成功 / 0 非自己的锁
    const val LOCK_RELEASE = """
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('DEL', KEYS[1])
  return 1
end
return 0
"""

    // 密码版本 seed-if-absent: 首次置 1、后续不覆盖、并发安全  KEYS[versionKey] ARGV[initVal]
    const val VERSION_SEED = "redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])"
}
