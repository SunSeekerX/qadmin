# 用户登录态缓存失效（角色/菜单/数据权限/用户变更后调用，使新权限立即生效）
# 逐字对齐 NestJS sys_redis_keys.ts clearUserSessionCache / clearUserSessionCacheBatch
module SessionCache
  module_function

  def redis = RedisConn.conn

  # 失效单个用户的全部登录态缓存 + 在线会话；版本号存在(在线)才自增使旧 token 失效
  def clear(user_id)
    redis.del(
      RedisKeys.admin_token(user_id),
      RedisKeys.admin_tokens(user_id),
      RedisKeys.admin_permissions(user_id),
      RedisKeys.admin_role_keys(user_id),
      RedisKeys.admin_roles(user_id),
      RedisKeys.admin_dept_id(user_id),
      RedisKeys.admin_dept_name(user_id),
      RedisKeys.admin_name(user_id),
      RedisKeys.admin_nick_name(user_id),
    )
    clear_online_sessions(user_id)
    redis.incr(RedisKeys.admin_version(user_id)) if redis.exists?(RedisKeys.admin_version(user_id))
  end

  # 批量失效（角色/菜单变更通常影响多个用户）
  def clear_batch(user_ids)
    user_ids.each { |uid| clear(uid) }
  end

  def clear_online_sessions(user_id)
    redis.del(RedisKeys.admin_online(user_id))
    cursor = '0'
    loop do
      cursor, keys = redis.scan(cursor, match: RedisKeys.admin_online_pattern(user_id), count: 50)
      redis.del(*keys) unless keys.empty?
      break if cursor == '0'
    end
  end
end
