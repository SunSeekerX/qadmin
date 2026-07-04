# Cron 调度后台线程：对齐分钟边界后每 60s tick 一次（缩小与 NestJS @Cron 的触发偏差）
# 复用 worker_registry 那种线程模型。分布式锁去重，puma 多 worker 各进程都跑也只执行一次
class CronScheduler
  def start
    @thread = Thread.new do
      # 对齐到下一分钟边界
      now = Time.now
      sleep(60 - now.sec - now.subsec.to_f)
      loop do
        safe_tick
        sleep 60
      end
    end
    Rails.logger.info('cron') { '定时任务调度已启动' }
  end

  private

  # tick 包裹：打印完整堆栈后吞掉，绝不让调度线程挂掉
  # with_connection：后台线程访问 AR 必须从连接池独立 checkout/checkin 连接（mysql2 原生 client
  # 非线程安全，且线程长期持有的连接会被 dev reaper/reload 回收成悬空指针 → C 层 segfault）
  def safe_tick
    ActiveRecord::Base.connection_pool.with_connection do
      JobService.tick
      # 内置资源采集任务（表大小 6h / Redis 内存 1h），与用户 cron 同一 60s tick，各自 trackWithLock 去重
      ResourceMonitorService.tick
      # API 日志清理（每天 02:00），tracker 锁去重，跨后端只清一次
      ApiLogCleanupJob.tick
      # 代理健康检查（每 2 分钟，cronEnabled 才跑），抢 leader 锁跨后端互斥
      ProxyHealthService.tick
    end
  rescue StandardError => e
    warn e.full_message
  end
end
