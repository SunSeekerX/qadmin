// 共享 Lua 脚本

// 锁续租: compare-and-pexpire（毫秒）
// KEYS: [lock_key]
// ARGV: [owner_token, ttl_ms]
// 返回: 1=续租成功, 0=不是自己的锁
export const LUA_LOCK_RENEW = `
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('PEXPIRE', KEYS[1], tonumber(ARGV[2]))
  return 1
end
return 0
`

// 锁续租: compare-and-expire（秒）
// KEYS: [lock_key]
// ARGV: [owner_token, ttl_sec]
// 返回: 1=续租成功, 0=不是自己的锁
export const LUA_LOCK_RENEW_SEC = `
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('EXPIRE', KEYS[1], tonumber(ARGV[2]))
  return 1
end
return 0
`

// 锁释放: compare-and-del
// KEYS: [lock_key]
// ARGV: [owner_token]
// 返回: 1=释放成功, 0=不是自己的锁
export const LUA_LOCK_RELEASE = `
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('DEL', KEYS[1])
  return 1
end
return 0
`
