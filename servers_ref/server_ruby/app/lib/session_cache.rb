# 用户登录态缓存失效（角色/菜单/数据权限/用户变更后调用，使新权限立即生效）
# 逐字对齐 NestJS sys_redis_keys.ts clearUserSessionCache / clearUserSessionCacheBatch
module SessionCache
  module_function

  def redis = RedisConn.conn

  REVOKE_SESSION = <<~LUA.freeze
    local removed = redis.call('SREM', KEYS[1], ARGV[1])
    if redis.call('GET', KEYS[2]) == ARGV[1] then removed = redis.call('DEL', KEYS[2]) end
    if KEYS[4] and redis.call('GET', KEYS[4]) == ARGV[1] then removed = redis.call('DEL', KEYS[4]) end
    if removed > 0 or KEYS[4] then redis.call('DEL', KEYS[3]) end
    return removed
  LUA

  def revoke(user_id, sid, token)
    keys = [RedisKeys.admin_tokens(user_id), RedisKeys.admin_token(user_id)]
    if sid.to_s.empty?
      keys << RedisKeys.admin_online(user_id)
    else
      keys << RedisKeys.admin_online_session(user_id, sid) << RedisKeys.admin_session_token(user_id, sid)
    end
    redis.eval(REVOKE_SESSION, keys: keys, argv: [token])
  end

  def clear_sessions(user_id)
    redis.del(RedisKeys.admin_token(user_id), RedisKeys.admin_tokens(user_id), RedisKeys.admin_online(user_id))
    [RedisKeys.admin_session_token(user_id, '*'), RedisKeys.admin_online_pattern(user_id)].each do |pattern|
      cursor = '0'
      loop do
        cursor, keys = redis.scan(cursor, match: pattern, count: 200)
        redis.del(*keys) unless keys.empty?
        break if cursor == '0'
      end
    end
  end

  def clear(user_id)
    redis.incr(RedisKeys.admin_version(user_id)) if redis.exists?(RedisKeys.admin_version(user_id))
    clear_sessions(user_id)
    redis.del(*RedisKeys.admin_cache_keys(user_id))
  end

  def clear_batch(user_ids)
    user_ids.each { |uid| clear(uid) }
  end
end
