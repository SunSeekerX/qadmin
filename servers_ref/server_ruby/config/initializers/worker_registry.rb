require 'json'

# 启动后台 worker 心跳线程 + cron 调度线程（每实例一个）。puma 多 worker 时各进程各自启动
# 仅在常驻服务进程启动（跳过 rake/console），避免一次性进程污染注册表/重复调度
Rails.application.config.after_initialize do
  if defined?(::Puma) || ENV['RUN_WORKER_REGISTRY'] == 'true'
    WorkerRegistry.new.start
    # cron 调度：分钟桶锁去重，多实例/多后端共跑也只执行一次
    CronScheduler.new.start
    # CPU 采样指令总线订阅（ruby 不支持真采样，仅应答不支持 + dispatch 转发给能采的后端）
    DiagProfileBus.start
    # 代理池：Redis 路由表为空时从 MySQL 种子（seed-if-absent，抢锁防多实例并发；不阻塞启动）
    Thread.new { ProxyPoolService.ensure_redis_state }
    # 压测：订阅跨 worker 停止信号总线（qadmin:proxy:stress:stop:*），运行该任务的 worker 收到后 abort
    ProxyStressService.start_stop_subscriber

    # 启动 Banner（对齐 llysc/Go/Rust 多行彩色格式）
    port = ENV.fetch('SERVER_PORT', '10011')
    prefix = AppEnv.api_global_prefix
    local_ip = begin
      require 'socket'
      Socket.ip_address_list.detect { |a| a.ipv4? && !a.ipv4_loopback? && !a.ipv4_multicast? }&.ip_address || '127.0.0.1'
    rescue
      '127.0.0.1'
    end
    biz_time = Time.now.in_time_zone(AppEnv.biz_timezone).strftime('%Y-%m-%d %H:%M:%S')

    puts
    puts "     \e[36m[PID #{Process.pid}] App running at:\e[0m"
    puts "     - APP_ENV:  \e[32m#{AppEnv.app_env}\e[0m"
    puts "     - Locale:   \e[32m#{Time.now}\e[0m"
    puts "     - 业务时区: \e[33m#{biz_time}\e[0m"
    puts "     - Local:    \e[32mhttp://localhost:#{port}#{prefix}/\e[0m"
    puts "     - Network:  \e[32mhttp://#{local_ip}:#{port}#{prefix}/\e[0m"
    puts
  end
end
