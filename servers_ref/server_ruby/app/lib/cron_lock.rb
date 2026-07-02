require 'securerandom'

# 分布式锁（cron 调度专用）。逐字对齐 NestJS DistributedLockService.tryAcquire/release + Go rds.TryAcquire/WithLock
# - try_acquire: SET key token NX PX ttl_ms，返回 owner token 或 nil
# - release: compare-and-del（Lua，仅 owner 可删）
# - with_run_lock: 抢运行锁 → 执行 → 释放（禁止并发运行用）；抢不到返回 :not_acquired
module CronLock
  module_function

  # compare-and-del：仅当值等于 token 才删（防误删他人锁）
  RELEASE_LUA = "if redis.call('get', KEYS[1]) == ARGV[1] then return redis.call('del', KEYS[1]) else return 0 end".freeze

  def redis = RedisConn.conn

  def try_acquire(lock_key, ttl_ms)
    token = SecureRandom.hex(16)
    ok = redis.set(lock_key, token, nx: true, px: ttl_ms)
    ok ? token : nil
  end

  def release(lock_key, token)
    redis.eval(RELEASE_LUA, keys: [lock_key], argv: [token]) == 1
  end

  # 抢运行锁执行（禁止并发）。抢不到返回 :not_acquired；抢到执行并在 ensure 释放
  def with_run_lock(lock_key, ttl_ms)
    token = try_acquire(lock_key, ttl_ms)
    return :not_acquired if token.nil?

    begin
      yield
    ensure
      release(lock_key, token)
    end
  end
end
