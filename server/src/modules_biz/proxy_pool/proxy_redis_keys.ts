// Redis Schema Registry — 代理池
// 当前代理绑定/并发完全在内存 Map 中，多进程方案迁移到 Redis 时启用

// ========== 代理池核心 Key ==========

// 前缀：builder / SCAN 通配 / strip 共用单一来源（均以冒号结尾）
const GROUP_MEMBERS_PREFIX = 'qadmin:proxy:group:members:'
const STATS_PREFIX = 'qadmin:proxy:stats:'

export const ProxyPoolKeys = {
  // Hash: proxyId → JSON(ProxyStaticConfig)
  configs: 'qadmin:proxy:configs',
  // Hash: groupId → JSON(ProxyGroup)
  groups: 'qadmin:proxy:groups',
  // 前缀：分组成员 key（SCAN/strip 用）
  groupMembersPrefix: GROUP_MEMBERS_PREFIX,
  // Set: member = proxyId
  groupMembers: (gid: number) => `${GROUP_MEMBERS_PREFIX}${gid}`,
  // SCAN 用通配符：分组成员
  groupMembersPattern: `${GROUP_MEMBERS_PREFIX}*`,
  // String: 路由表版本号（管理后台每次更新 +1）
  routeVersion: 'qadmin:proxy:route:version',
  // 前缀：运行时统计 key（SCAN/strip 用）
  statsPrefix: STATS_PREFIX,
  // Hash: 运行时统计 per-context（权重/滑动窗口/熔断状态）
  stats: (proxyId: number, ctx: string) => `${STATS_PREFIX}${proxyId}:${ctx}`,
  // ZSet: member=stats key，score=Redis 写入毫秒；随统计一起续租并清理过期成员
  statsKeys: (proxyId: number) => `qadmin:proxy:stats_keys:${proxyId}`,
  // List: 健康检查历史（最多 50 条，7 天 TTL）
  healthHistory: (proxyId: number) => `qadmin:proxy:health_history:${proxyId}`,
  // Pub/Sub channel: 配置变更通知广播
  configChangedChannel: 'qadmin:proxy:config-changed',
  // String: 健康检查 leader election 锁
  healthCheckLock: 'qadmin:proxy:health_check_lock',
  // String "1" NX TTL: half_open 探测锁
  statsProbe: (proxyId: number, ctx: string) => `${STATS_PREFIX}${proxyId}:${ctx}:probe`,
  // SCAN 用通配符
  statsPattern: `${STATS_PREFIX}*`,
  // 用于 SCAN 时过滤 probe key
  statsProbeSuffix: ':probe',
} as const

// ========== Lua 脚本 ==========

// compare-and-delete: 仅当锁的 owner 匹配时才 DEL（防止误删其他 worker 的锁）
export const RELEASE_LOCK_LUA = `if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('del',KEYS[1]) else return 0 end`
// compare-and-expire: 仅当锁的 owner 匹配时才续租
export const RENEW_LOCK_LUA = `if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('expire',KEYS[1],ARGV[2]) else return 0 end`

// KEYS: stats hash、按代理索引；ARGV: shard、JSON（恢复索引时留空）、TTL秒。
export const WRITE_STATS_LUA = `
if ARGV[2] ~= '' then
  local kind = redis.call('TYPE', KEYS[1]).ok
  if kind ~= 'none' and kind ~= 'hash' then redis.call('DEL', KEYS[1]) end
  redis.call('HSET', KEYS[1], ARGV[1], ARGV[2])
end
if redis.call('EXISTS', KEYS[1]) == 0 then return 0 end
redis.call('EXPIRE', KEYS[1], ARGV[3])
local clock = redis.call('TIME')
local now = tonumber(clock[1]) * 1000 + math.floor(tonumber(clock[2]) / 1000)
redis.call('ZADD', KEYS[2], now, KEYS[1])
redis.call('ZREMRANGEBYSCORE', KEYS[2], '-inf', now - tonumber(ARGV[3]) * 1000)
redis.call('EXPIRE', KEYS[2], ARGV[3])
return 1`

export const ProxyPoolKeyTTL = {
  STATS: 120,
  HEALTH_HISTORY: 7 * 24 * 60 * 60, // 7 天
} as const

export const ProxyPoolKeyLimits = {
  HEALTH_HISTORY_MAX: 50,
} as const

// ========== TLS 指纹配置 ==========

export const TlsFingerprintKeys = {
  changedChannel: 'qadmin:tls_fp:changed',
  versionKey: 'qadmin:tls_fp:version',
} as const

// ========== 压测任务 ==========

export const ProxyStressKeys = {
  // Hash: { status, ticket, createdAt, proxyId, mode, result?, error? } — 任务元数据，任何 worker 可读
  task: (taskId: string) => `qadmin:proxy:stress:task:${taskId}`,
  // Set: 当前租户运行中的 taskId；完成时移除，随任务租期续期
  tenantTasks: (tenantId: number) => `qadmin:proxy:stress:tenant:${tenantId}:tasks`,
  // Pub/Sub channel: 进度快照广播，SSE 订阅用
  progressChannel: (taskId: string) => `qadmin:proxy:stress:progress:${taskId}`,
  // Pub/Sub channel: 跨 worker 停止信号，运行任务的 worker 订阅
  stopChannel: (taskId: string) => `qadmin:proxy:stress:stop:${taskId}`,
  // String: 活跃任务计数（INCR/DECR 原子操作，限制全局并发）
  activeCount: 'qadmin:proxy:stress:active_count',
} as const

export const ProxyStressKeyTTL = {
  TASK: 10 * 60, // 10 分钟
} as const

export const ProxyStressKeyLimits = {
  MAX_CONCURRENT_TASKS: 2,
} as const

// ========== 通用代理绑定 @planned ==========

// qadmin:proxy:binding:{channelId} — 渠道级绑定
export interface ProxyBindingFields {
  [keyId: string]: string // keyId → proxyId
}

export const ProxyBindingKeys = {
  // Hash: ProxyBindingFields
  binding: (channelId: number) => `qadmin:proxy:binding:${channelId}`,
  // Set: member = "{channelId}:{keyId}"
  proxyKeys: (proxyId: number) => `qadmin:proxy:keys:${proxyId}`,
  // 裸前缀（传给 Lua 脚本拼接 :{proxyId}）
  proxyKeysPrefix: 'qadmin:proxy:keys',
  // Set: member = "{channelId}:{keyId}"
  dirty: 'qadmin:proxy:binding:dirty',
} as const

// ========== 代理池分布式锁（跨后端契约，与 Go/Rust 逐字一致）==========

export const ProxyLockKeys = {
  // 快照入库全局锁（5min flush_snapshots_to_mysql）
  mysqlSync: 'qadmin:proxy:mysql_sync',
  // 主表累计统计回写全局锁（60s）
  mainSync: 'qadmin:proxy:main_sync',
  // 分组写操作分布式锁
  groupWriteLock: 'qadmin:proxy:group_write_lock',
  // 启动种子分布式锁
  seedLock: 'qadmin:lock:proxy:seed',
  // reconcile 增量同步分布式锁
  reconcileLock: 'qadmin:lock:proxy:reconcile',
} as const

export const ProxyLockTTL = {
  MAIN_SYNC_MS: 30_000,        // 30s
  GROUP_WRITE_LOCK_MS: 10_000, // 10s
  SYNC_LOCK_MS: 30_000,        // 30s（seed/reconcile）
} as const
