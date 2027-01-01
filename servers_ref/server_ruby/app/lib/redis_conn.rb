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

  # redis INFO 文本或 Hash → 统一字符串键值 Hash（跳过 # 注释与空行，按首个冒号分隔）
  def parse_info(info)
    result = {}
    if info.is_a?(Hash)
      info.each { |k, v| result[k.to_s] = v.to_s }
      return result
    end
    info.to_s.each_line do |line|
      trimmed = line.strip
      next if trimmed.empty? || trimmed.start_with?('#')

      idx = trimmed.index(':')
      next if idx.nil?

      result[trimmed[0...idx]] = trimmed[(idx + 1)..]
    end
    result
  end
end
