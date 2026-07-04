require 'socket'

# Worker 注册与心跳：注册进 qadmin:workers，10s 续期心跳，进程退出注销
# 跨语言协同契约（与 NestJS/Go/Rust/PHP 共享 qadmin:workers），lang=ruby
# worker 标识用 hostname_pid（对齐 PHP 的 php_{hostname}_{pid} 命名风格）
# 骨架仅做注册 + 心跳，cron 调度待补（见 README knownGaps）
class WorkerRegistry
  LANG = 'ruby'.freeze

  def initialize
    @hostname = ENV['HOSTNAME'] || ENV['COMPUTERNAME'] || Socket.gethostname
    @pid = Process.pid
    @worker_id = "ruby_#{@hostname}_#{@pid}"
    @started_at = Time.now.utc.strftime('%Y-%m-%dT%H:%M:%SZ')
    @redis = RedisConn.conn
  end

  def start
    safe { register }
    @thread = Thread.new do
      loop do
        sleep RedisKeys::HEARTBEAT_RENEW_SEC
        safe { heartbeat }
      end
    end
    at_exit { safe { deregister } }
    Rails.logger.info('worker') { "注册完成: #{@worker_id}" }
  end

  private

  # 后台任务包裹：打印完整堆栈后吞掉，绝不让心跳线程挂掉
  def safe
    yield
  rescue StandardError => e
    warn e.full_message
  end

  def info(with_heartbeat: false)
    h = { lang: LANG, pid: @pid, hostname: @hostname, startedAt: @started_at }
    h[:lastHeartbeat] = Time.now.utc.strftime('%Y-%m-%dT%H:%M:%SZ') if with_heartbeat
    h.to_json
  end

  def register
    @redis.hset(RedisKeys::WORKERS, @worker_id, info)
    @redis.set(RedisKeys.worker_heartbeat(@worker_id), '1', px: RedisKeys::TTL_HEARTBEAT_MS)
  end

  def heartbeat
    @redis.set(RedisKeys.worker_heartbeat(@worker_id), '1', px: RedisKeys::TTL_HEARTBEAT_MS)
    @redis.hset(RedisKeys::WORKERS, @worker_id, info(with_heartbeat: true))
  end

  def deregister
    @redis.hdel(RedisKeys::WORKERS, @worker_id)
    @redis.del(RedisKeys.worker_heartbeat(@worker_id))
  end
end
