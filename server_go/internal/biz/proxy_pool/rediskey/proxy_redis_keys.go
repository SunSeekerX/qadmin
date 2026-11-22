package rediskey

// Redis Schema Registry — 代理池
// 对标 NestJS server/src/modules_biz/proxy_pool/proxy_redis_keys.ts
// 当前代理绑定/并发完全在内存 Map 中，多进程方案迁移到 Redis 时启用

import (
	"fmt"
	"time"

	baseRedisKey "server_go/internal/base/rediskey"
)

// 三个域前缀均派生自 base 包的 GlobalPrefix（qadmin:），全局单一来源
const ProxyPrefix = baseRedisKey.GlobalPrefix + "proxy:"
const TlsPrefix = baseRedisKey.GlobalPrefix + "tls_fp:"
const LockProxyPrefix = baseRedisKey.GlobalPrefix + "lock:proxy:"

// ========== 通用代理绑定 @planned ==========

// ProxyBinding 渠道级代理绑定 — Hash: keyId → proxyId
func ProxyBinding(channelID int) string {
	return fmt.Sprintf("%sbinding:%d", ProxyPrefix, channelID)
}

// ProxyKeysPrefix 反向集合裸前缀 — 传给 LuaProxyBind/Unbind 当 reverse_set_prefix，Lua 内自拼 :{proxyId}，与 NestJS RelayKeyPrefixes.proxyKeys 一致
const ProxyKeysPrefix = ProxyPrefix + "keys"

// ProxyKeys 代理关联的 key 集合 — Set: member = "{channelId}:{keyId}"
func ProxyKeys(proxyID int) string { return fmt.Sprintf("%s:%d", ProxyKeysPrefix, proxyID) }

// ProxyBindingDirty 代理绑定脏标记 — Set: member = "{channelId}:{keyId}"
const ProxyBindingDirty = ProxyPrefix + "binding:dirty"

// ========== 代理池核心 Key ==========

// ProxyConfigs Hash: proxyId → JSON(ProxyStaticConfig)
const ProxyConfigs = ProxyPrefix + "configs"

// ProxyGroups Hash: groupId → JSON(ProxyGroup)
const ProxyGroups = ProxyPrefix + "groups"

// ProxyGroupMembersPrefix 分组成员 key 前缀（SCAN/TrimPrefix 用）
const ProxyGroupMembersPrefix = ProxyPrefix + "group:members:"

// ProxyGroupMembers Set: member = proxyId
func ProxyGroupMembers(groupID int) string {
	return fmt.Sprintf("%s%d", ProxyGroupMembersPrefix, groupID)
}

// ProxyRouteVersion String: 路由表版本号（管理后台每次更新 +1）
const ProxyRouteVersion = ProxyPrefix + "route:version"

// ProxyStats Hash: field=shardID(hostname_instance_pid), value=JSON(ProxyRuntimeState) per-context 运行时统计, TTL 120s
func ProxyStats(proxyID int, ctx string) string {
	return fmt.Sprintf("%s%d:%s", ProxyStatsPrefix, proxyID, ctx)
}

func ProxyStatsKeys(proxyID int) string { return fmt.Sprintf("%sstats_keys:%d", ProxyPrefix, proxyID) }

const WriteStatsLua = `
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

// ProxyStatsPrefix stats key 前缀（SCAN/TrimPrefix 用）
const ProxyStatsPrefix = ProxyPrefix + "stats:"

// ProxyConfigChangedChannel Pub/Sub channel: 配置变更通知广播
const ProxyConfigChangedChannel = ProxyPrefix + "config-changed"

// ========== TLS 指纹缓存（对标 NestJS TlsFingerprintKeys） ==========

// TlsFingerprintVersionKey String: 版本号 (INCR)，版本轮询兜底对账
const TlsFingerprintVersionKey = TlsPrefix + "version"

// TlsFingerprintChangedChannel Pub/Sub channel: TLS 指纹变更信号
const TlsFingerprintChangedChannel = TlsPrefix + "changed"

// ========== 健康检查 ==========

// HealthCheckLock 全量健康检查分布式锁 — String: lockToken, NX
func HealthCheckLock() string { return ProxyPrefix + "health_check_lock" }

// ProxyHealthHistory 代理健康检查历史 — List: JSON
func ProxyHealthHistory(proxyID int) string {
	return fmt.Sprintf("%shealth_history:%d", ProxyPrefix, proxyID)
}

// ProxyStatsProbe half_open 探测锁 — String: "1", NX, TTL ProbeExpiry
func ProxyStatsProbe(proxyID int, ctx string) string {
	return fmt.Sprintf("%sstats:%d:%s:probe", ProxyPrefix, proxyID, ctx)
}

// ProxyStatsPattern SCAN 用通配符
const ProxyStatsPattern = ProxyStatsPrefix + "*"

// ProxyStatsProbeSuffix 用于 SCAN 时过滤 probe key
const ProxyStatsProbeSuffix = ":probe"

// ========== 压测任务（对标 NestJS ProxyStressKeys） ==========

// ProxyStressTask Hash: 任务元数据 — String: JSON
func ProxyStressTask(taskID string) string {
	return fmt.Sprintf("%sstress:task:%s", ProxyPrefix, taskID)
}

func ProxyStressTenantTasks(tenantID int) string {
	return fmt.Sprintf("%sstress:tenant:%d:tasks", ProxyPrefix, tenantID)
}

// ProxyStressProgressChannel Pub/Sub channel: 进度快照广播
func ProxyStressProgressChannel(taskID string) string {
	return fmt.Sprintf("%sstress:progress:%s", ProxyPrefix, taskID)
}

// ProxyStressStopChannel Pub/Sub channel: 跨 worker 停止信号
func ProxyStressStopChannel(taskID string) string {
	return fmt.Sprintf("%sstress:stop:%s", ProxyPrefix, taskID)
}

// ProxyStressActiveCount String: 活跃任务计数
const ProxyStressActiveCount = ProxyPrefix + "stress:active_count"

// ProxyGroupMembersPattern SCAN 用通配符：分组成员
const ProxyGroupMembersPattern = ProxyGroupMembersPrefix + "*"

// ========== 代理池分布式锁（跨后端契约，与 NestJS/Rust 逐字一致）==========

// ProxyMysqlSyncLock 快照入库全局锁（5min flush_snapshots_to_mysql）
const ProxyMysqlSyncLock = ProxyPrefix + "mysql_sync"

// ProxyMainSyncLock 主表累计统计回写全局锁（60s）
const ProxyMainSyncLock = ProxyPrefix + "main_sync"

// ProxyGroupWriteLock 分组写操作分布式锁
const ProxyGroupWriteLock = ProxyPrefix + "group_write_lock"

// ProxySeedLock 启动种子分布式锁
const ProxySeedLock = LockProxyPrefix + "seed"

// ProxyReconcileLock reconcile 增量同步分布式锁
const ProxyReconcileLock = LockProxyPrefix + "reconcile"

// ========== TTL 配置 ==========

const (
	TTLProxyStats         = 120 * time.Second
	TTLProxySlot          = 30 * time.Minute    // 并发槽位兜底 @planned
	TTLProxyHealthHistory = 7 * 24 * time.Hour  // 健康检查历史
	TTLProxyProbe         = 60 * time.Second     // half_open 探测锁
	TTLProxyStressTask    = 10 * time.Minute    // 压测任务元数据
	TTLMainSyncLock       = 30 * time.Second    // 主表回写锁
	TTLGroupWriteLock     = 10 * time.Second    // 分组写操作锁
	TTLSyncLock           = 30 * time.Second    // seed/reconcile 锁
)

const (
	MaxStressConcurrentTasks = 2
)

// ========== Lua 脚本 ==========

// ReleaseLockLua compare-and-delete: 仅当锁 owner 匹配时才 DEL
const ReleaseLockLua = `if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('del',KEYS[1]) else return 0 end`

// RenewLockLua compare-and-expire: 仅当锁 owner 匹配时才续租
const RenewLockLua = `if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('expire',KEYS[1],ARGV[2]) else return 0 end`
