require_relative '../../app/lib/nest_logger'

Rails.application.configure do
  config.cache_classes = true
  config.eager_load = true
  config.consider_all_requests_local = false
  config.log_level = :info
  # 统一日志格式 [Ruby] PID  - 时间  LEVEL [ctx] message + WARN 及以上分流 stderr（见 app/lib/nest_logger.rb）；
  # 落盘轮转由容器 entrypoint 负责（tee app.log/err.log + copytruncate 50MB×5 gz）
  config.logger = NestLogger.new
end
