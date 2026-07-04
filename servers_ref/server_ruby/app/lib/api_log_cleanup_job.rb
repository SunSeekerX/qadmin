require 'json'

# API 日志定时清理：每天业务时区 02:00 按保留天数删除过期访问/错误日志
# 逐行对齐 NestJS ApiLogCleanupJob(@Cron('0 0 2 * * *', timeZone=BIZ_TIMEZONE))
# 由 CronScheduler 每分钟 tick 调用：cron 时刻匹配 + tracker 锁去重（跨后端每天只清一次）
class ApiLogCleanupJob
  TASK_NAME = 'infra.apiLogCleanup'.freeze
  CRON = '0 2 * * *'.freeze            # 标准 5 段：每天 02:00（NestJS 6 段去秒后等价）
  TRACK_LOCK_TTL_MS = 120_000          # tracker 锁 PX，跨后端互斥

  class << self
    def redis = RedisConn.conn

    # cron 入口（CronScheduler 每分钟调用）：到点抢 tracker 锁，抢到才清理
    def tick
      now = Time.now.utc
      return unless CronMatch.matches_minute?(CronMatch.normalize(CRON), now)
      return if redis.sismember(RedisKeys::CRON_TRACKER_DISABLED, TASK_NAME)

      run_with_lock { handle }
    end

    # 按保留天数分批删除过期日志（保留天数为 0 时关闭对应清理）
    def handle
      access_days = Env.api_access_log_retention_days
      error_days = Env.api_error_log_retention_days
      Rails.logger.info('apiLogCleanup') { "start accessDays=#{access_days} errorDays=#{error_days}" }
      if access_days.positive?
        deleted = ApiLogService.clean_access_before(days_ago(access_days))
        Rails.logger.info('apiLogCleanup') { "access deleted=#{deleted}" }
      end
      if error_days.positive?
        deleted = ApiLogService.clean_error_before(days_ago(error_days))
        Rails.logger.info('apiLogCleanup') { "error deleted=#{deleted}" }
      end
    end

    private

    # 抢 tracker 锁执行 + 上报 last_runs/failures（对齐 ResourceMonitorService.run_with_lock）
    def run_with_lock
      lock_key = RedisKeys.cron_tracker_lock(TASK_NAME)
      token = CronLock.try_acquire(lock_key, TRACK_LOCK_TTL_MS)
      return if token.nil? # 他端已执行

      started = Time.now.utc
      err = nil
      begin
        yield
      rescue StandardError => e
        warn e.full_message
        err = e
      ensure
        record_run(started, err)
        CronLock.release(lock_key, token)
      end
    end

    def record_run(started_at, err)
      last_run = {
        at: started_at.strftime('%Y-%m-%dT%H:%M:%S.%LZ'),
        durationMs: ((Time.now.utc - started_at) * 1000).to_i,
        success: err.nil?
      }
      last_run[:error] = err.message.to_s if err
      redis.hset(RedisKeys::CRON_TRACKER_LAST_RUNS, TASK_NAME, last_run.to_json)
      if err.nil?
        redis.hset(RedisKeys::CRON_TRACKER_FAILURES, TASK_NAME, '0')
      else
        redis.hincrby(RedisKeys::CRON_TRACKER_FAILURES, TASK_NAME, 1)
      end
    rescue StandardError => e
      warn e.full_message
    end

    # 当前时间往前 n 天（UTC，与 create_time 存储一致）
    def days_ago(days)
      Time.now.utc - days * 86_400
    end
  end
end
