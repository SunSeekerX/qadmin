require 'securerandom'

# 代理池 Redis Schema Registry —— 跨后端逐字一致契约，禁止在 service 硬编码 key 字符串
# 逐字对齐 NestJS proxy_redis_keys.ts / Go rediskey / Rust redis_keys.rs
module ProxyRedisKeys
  module_function

  # ========== 前缀（builder / SCAN 通配 / strip 共用单一来源，均以冒号结尾）==========
  GROUP_MEMBERS_PREFIX = 'qadmin:proxy:group:members:'.freeze
  STATS_PREFIX = 'qadmin:proxy:stats:'.freeze

  # ========== 代理池核心 Key ==========
  CONFIGS = 'qadmin:proxy:configs'.freeze                 # Hash: proxyId → JSON(ProxyStaticConfig)
  GROUPS = 'qadmin:proxy:groups'.freeze                   # Hash: groupId → JSON(ProxyGroup)
  GROUP_MEMBERS_PATTERN = "#{GROUP_MEMBERS_PREFIX}*".freeze # SCAN 用通配符：分组成员
  ROUTE_VERSION = 'qadmin:proxy:route:version'.freeze     # String: 路由表版本号（INCR 广播用）
  CONFIG_CHANGED_CHANNEL = 'qadmin:proxy:config-changed'.freeze # Pub/Sub channel: 配置变更通知广播
  HEALTH_CHECK_LOCK = 'qadmin:proxy:health_check_lock'.freeze   # String: 健康检查 leader election 锁
  STATS_PATTERN = "#{STATS_PREFIX}*".freeze               # SCAN 用通配符
  STATS_PROBE_SUFFIX = ':probe'.freeze                    # 用于 SCAN 时过滤 probe key

  # Set: member = proxyId（分组成员）
  def group_members(gid) = "#{GROUP_MEMBERS_PREFIX}#{gid}"
  # Hash: 运行时统计 per-context（权重/滑动窗口/熔断状态）
  def stats(proxy_id, ctx) = "#{STATS_PREFIX}#{proxy_id}:#{ctx}"
  # List: 健康检查历史（最多 HEALTH_HISTORY_MAX 条，HEALTH_HISTORY TTL）
  def health_history(proxy_id) = "qadmin:proxy:health_history:#{proxy_id}"
  # String "1" NX TTL: half_open 探测锁
  def stats_probe(proxy_id, ctx) = "#{STATS_PREFIX}#{proxy_id}:#{ctx}:probe"

  # ========== Lua 脚本 ==========
  # compare-and-delete: 仅当锁的 owner 匹配时才 DEL（防止误删其他 worker 的锁）
  RELEASE_LOCK_LUA = "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('del',KEYS[1]) else return 0 end".freeze
  # compare-and-expire: 仅当锁的 owner 匹配时才续租
  RENEW_LOCK_LUA = "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('expire',KEYS[1],ARGV[2]) else return 0 end".freeze

  # ========== TTL / 限额 ==========
  HEALTH_HISTORY_TTL = 7 * 24 * 60 * 60  # 7 天（秒）
  HEALTH_HISTORY_MAX = 50

  # ========== 代理池分布式锁（跨后端契约，与 Go/Rust 逐字一致）==========
  MYSQL_SYNC_LOCK = 'qadmin:proxy:mysql_sync'.freeze         # 快照入库全局锁
  MAIN_SYNC_LOCK = 'qadmin:proxy:main_sync'.freeze           # 主表累计统计回写全局锁
  GROUP_WRITE_LOCK = 'qadmin:proxy:group_write_lock'.freeze  # 分组写操作分布式锁
  SEED_LOCK = 'qadmin:lock:proxy:seed'.freeze                # 启动种子分布式锁
  RECONCILE_LOCK = 'qadmin:lock:proxy:reconcile'.freeze      # reconcile 增量同步分布式锁

  MAIN_SYNC_TTL_MS = 30_000        # 30s
  GROUP_WRITE_LOCK_TTL_MS = 10_000 # 10s
  SYNC_LOCK_TTL_MS = 30_000        # 30s（seed/reconcile）

  # ========== TLS 指纹配置 ==========
  TLS_FP_CHANGED_CHANNEL = 'qadmin:tls_fp:changed'.freeze
  TLS_FP_VERSION = 'qadmin:tls_fp:version'.freeze

  # ========== 压测任务（跨 worker 运行态契约，与 NestJS proxy_redis_keys.ts ProxyStressKeys 逐字一致）==========
  STRESS_ACTIVE_COUNT = 'qadmin:proxy:stress:active_count'.freeze # String: 活跃任务计数（INCR/DECR 原子，限制全局并发）

  # Hash: { status, ticket, createdAt, proxyId, mode, result?, error? } —— 任务元数据，任何 worker 可读
  def stress_task(task_id) = "qadmin:proxy:stress:task:#{task_id}"
  def stress_tenant_tasks(tenant_id) = "qadmin:proxy:stress:tenant:#{tenant_id}:tasks"
  # Pub/Sub channel: 进度快照广播，SSE 订阅用
  def stress_progress_channel(task_id) = "qadmin:proxy:stress:progress:#{task_id}"
  # Pub/Sub channel: 跨 worker 停止信号，运行任务的 worker 订阅
  def stress_stop_channel(task_id) = "qadmin:proxy:stress:stop:#{task_id}"
  # psubscribe 用通配符（stop 信号）
  STRESS_STOP_PATTERN = 'qadmin:proxy:stress:stop:*'.freeze
  # SCAN 用前缀（listTasks）
  STRESS_TASK_PREFIX = 'qadmin:proxy:stress:task:'.freeze

  STRESS_TASK_TTL = 10 * 60         # 10 分钟（秒）
  STRESS_ACTIVE_COUNT_TTL = 30 * 60 # 兜底 TTL，覆盖最长任务时长
  STRESS_MAX_CONCURRENT_TASKS = 2
end
