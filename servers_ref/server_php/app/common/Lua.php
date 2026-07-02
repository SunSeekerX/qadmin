<?php

namespace app\common;

// 共享 Lua 脚本，与 NestJS/Go 完全一致（跨端锁互斥靠相同语义）
class Lua
{
    // 续租：compare-and-pexpire。KEYS[1]=lock_key ARGV[1]=token ARGV[2]=ttl_ms
    const LOCK_RENEW = <<<'LUA'
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('PEXPIRE', KEYS[1], tonumber(ARGV[2]))
  return 1
end
return 0
LUA;

    // 释放：compare-and-del。KEYS[1]=lock_key ARGV[1]=token
    const LOCK_RELEASE = <<<'LUA'
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('DEL', KEYS[1])
  return 1
end
return 0
LUA;
}
