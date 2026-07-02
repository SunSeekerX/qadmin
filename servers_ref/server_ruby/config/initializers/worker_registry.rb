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
  end
end
