# Puma：API-only 常驻服务
port ENV.fetch('SERVER_PORT', 10011).to_i
environment ENV.fetch('APP_ENV', 'development')

workers ENV.fetch('WEB_CONCURRENCY', 0).to_i
threads_count = ENV.fetch('RAILS_MAX_THREADS', 5).to_i
threads threads_count, threads_count

plugin :tmp_restart
