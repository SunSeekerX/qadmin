// 代理池模块 Redis key 生成函数
// 对标 NestJS: server/src/modules_biz/proxy_pool/proxy_redis_keys.ts

use const_format::concatcp;

// ========== 前缀常量 ==========
// 全部 key 用 concatcp! 从 core PREFIX 派生，单一来源
pub const PROXY_PREFIX: &str = concatcp!(qadmin_core::redis_keys::PREFIX, "proxy:");
pub const LOCK_PROXY_PREFIX: &str = concatcp!(qadmin_core::redis_keys::PREFIX, "lock:proxy:");
pub const TLS_PREFIX: &str = concatcp!(qadmin_core::redis_keys::PREFIX, "tls_fp:");

// ========== TTL 常量（秒） ==========

pub const TTL_HEALTH_HISTORY: u64 = 604800; // 7 天
pub const MAX_HEALTH_HISTORY: i64 = 50; // 每个代理最多保留 50 条历史
pub const TTL_STATS: u64 = 120; // 运行态统计 2 分钟 TTL（对齐 NestJS）
pub const TTL_STRESS_TASK: u64 = 600; // 10 分钟
pub const TTL_STRESS_ACTIVE_COUNT: u64 = 1800; // 30 分钟
pub const MAX_STRESS_CONCURRENT_TASKS: i64 = 2;

// ========== Lua 脚本 ==========

pub const LUA_WRITE_STATS: &str = r#"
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
return 1"#;

// 释放分布式锁（CAS: 只有持有者能释放）
pub const LUA_RELEASE_LOCK: &str = r#"
if redis.call("GET", KEYS[1]) == ARGV[1] then
  return redis.call("DEL", KEYS[1])
else
  return 0
end
"#;

// 续期分布式锁（CAS: 只有持有者能续期）
pub const LUA_RENEW_LOCK: &str = r#"
if redis.call("GET", KEYS[1]) == ARGV[1] then
  return redis.call("PEXPIRE", KEYS[1], ARGV[2])
else
  return 0
end
"#;

// CAS INCR 路由版本号：只在版本仍等于 ARGV[1] 时 INCR（防止覆盖其他后端 reconcile 期间的写入）
// 与 NestJS syncConfigsToRedis / Go syncConfigsToRedisInner 的 CAS Lua 逐字一致，三端共享语义
pub const LUA_CAS_INCR_VERSION: &str = r#"local v = tonumber(redis.call('GET', KEYS[1]) or '0'); if v == tonumber(ARGV[1]) then redis.call('INCR', KEYS[1]); return 1 end; return 0"#;

// ========== 配置 Hash ==========

// Hash: proxyId → JSON(ProxyStaticConfig)
pub fn configs() -> &'static str { concatcp!(PROXY_PREFIX, "configs") }

// Hash: groupId → JSON(ProxyGroup)
pub fn groups() -> &'static str { concatcp!(PROXY_PREFIX, "groups") }

// 前缀（带尾冒号）：builder + SCAN/strip 共用单一来源
pub const GROUP_MEMBERS_PREFIX: &str = concatcp!(PROXY_PREFIX, "group:members:");

// Set: member = proxyId
pub fn group_members(group_id: i32) -> String {
  format!("{GROUP_MEMBERS_PREFIX}{group_id}")
}

pub fn group_members_scan_pattern() -> String { format!("{GROUP_MEMBERS_PREFIX}*") }

// String: 路由表版本号（管理后台每次更新 +1）
pub fn route_version() -> &'static str { concatcp!(PROXY_PREFIX, "route:version") }

// Pub/Sub channel: 配置变更通知广播
pub fn config_changed_channel() -> &'static str { concatcp!(PROXY_PREFIX, "config-changed") }

// ========== 运行态统计 ==========

// 前缀（带尾冒号）：builder + SCAN/strip 共用单一来源
pub const STATS_PREFIX: &str = concatcp!(PROXY_PREFIX, "stats:");

// Hash: 运行时统计 per-context（权重/滑动窗口/熔断状态）
pub fn stats(proxy_id: i32, context_key: &str) -> String {
  format!("{STATS_PREFIX}{proxy_id}:{context_key}")
}

pub fn stats_keys(proxy_id: i32) -> String {
  format!("{PROXY_PREFIX}stats_keys:{proxy_id}")
}

// ========== 健康检查 ==========

pub fn health_history(proxy_id: i32) -> String {
  format!("{PROXY_PREFIX}health_history:{proxy_id}")
}

// 健康检查分布式锁
pub fn health_check_lock() -> &'static str { concatcp!(PROXY_PREFIX, "health_check_lock") }

// 快照入库全局锁（5min flush_snapshots_to_mysql，对标 NestJS withLock('qadmin:proxy:mysql_sync')，全局只一个实例写）
pub fn proxy_mysql_sync_lock() -> &'static str { concatcp!(PROXY_PREFIX, "mysql_sync") }

// biz_proxy 主表累计统计回写全局锁（60s syncProxyStatsToMySQL，对标 NestJS withLock('qadmin:proxy:mysql_sync', 30s)）
// 与 proxy_mysql_sync_lock(per-context 快照)分开，避免两条 MySQL 写定时器互相饿死
pub fn proxy_main_sync_lock() -> &'static str { concatcp!(PROXY_PREFIX, "main_sync") }
pub const TTL_MAIN_SYNC_LOCK: i64 = 30; // 30s，对齐 NestJS withLock 第二参

// 分组写操作分布式锁（对齐 NestJS: qadmin:proxy:group_write_lock）
pub fn group_write_lock() -> &'static str { concatcp!(PROXY_PREFIX, "group_write_lock") }
pub const TTL_GROUP_WRITE_LOCK_MS: i64 = 10_000;

// 启动种子分布式锁：Redis 配置为空时只允许一个后端从 MySQL 种子（对齐 NestJS withLock('qadmin:lock:proxy:seed')，三端共享）
pub fn seed_lock() -> &'static str { concatcp!(LOCK_PROXY_PREFIX, "seed") }

// reconcile 增量同步分布式锁：防止多后端同时全量 reconcile 互相覆盖（对齐 NestJS/Go withLock('qadmin:lock:proxy:reconcile')，三端共享）
pub fn reconcile_lock() -> &'static str { concatcp!(LOCK_PROXY_PREFIX, "reconcile") }

// seed/reconcile 锁 TTL：30s（对齐 NestJS withLock 第二参 30_000ms）
pub const TTL_SYNC_LOCK: i64 = 30;

// ========== 压测任务 ==========

pub fn stress_task(task_id: &str) -> String {
  format!("{PROXY_PREFIX}stress:task:{task_id}")
}

pub fn stress_tenant_tasks(tenant_id: i32) -> String {
  format!("{PROXY_PREFIX}stress:tenant:{tenant_id}:tasks")
}

pub fn stress_progress_channel(task_id: &str) -> String {
  format!("{PROXY_PREFIX}stress:progress:{task_id}")
}

pub fn stress_stop_channel(task_id: &str) -> String {
  format!("{PROXY_PREFIX}stress:stop:{task_id}")
}

pub fn stress_active_count() -> &'static str { concatcp!(PROXY_PREFIX, "stress:active_count") }

// ========== 代理绑定（渠道级） ==========

// Hash: keyId -> proxyId
pub fn binding(channel_id: i32) -> String {
  format!("{PROXY_PREFIX}binding:{channel_id}")
}

// Set: members = "{channelId}:{keyId}"
pub fn proxy_keys(proxy_id: i32) -> String {
  format!("{PROXY_PREFIX}keys:{proxy_id}")
}

// Set: 脏标记
pub fn binding_dirty() -> &'static str { concatcp!(PROXY_PREFIX, "binding:dirty") }

// ========== TLS 指纹配置 ==========

// String: TLS 指纹配置版本号（CRUD 时 INCR，无 TTL，FLUSHDB 后从 0 重建）
// 对齐 NestJS: proxy_redis_keys.ts TlsFingerprintKeys.versionKey
pub fn tls_fp_version() -> &'static str { concatcp!(TLS_PREFIX, "version") }

// Pub/Sub channel: TLS 指纹配置变更通知（CRUD 后 PUBLISH 新版本号字符串）
// 对齐 NestJS: proxy_redis_keys.ts TlsFingerprintKeys.changedChannel
pub fn tls_fp_changed_channel() -> &'static str { concatcp!(TLS_PREFIX, "changed") }
