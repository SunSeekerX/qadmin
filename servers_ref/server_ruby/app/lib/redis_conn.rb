require 'redis'

# Redis 单例连接（跨后端共享同一实例）。Redis 默认不会失败，不写补偿/重试/降级
# 命名 RedisConn 避免与 redis-client gem 顶层 RedisClient 常量冲突
module RedisConn
  module_function

  def conn
    @conn ||= Redis.new(
      host: Env.redis_host,
      port: Env.redis_port,
      db: Env.redis_db,
      password: Env.redis_password.empty? ? nil : Env.redis_password,
    )
  end
end
