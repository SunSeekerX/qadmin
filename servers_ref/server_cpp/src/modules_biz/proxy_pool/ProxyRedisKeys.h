// Redis Schema Registry — 代理池（逐字对齐 NestJS proxy_redis_keys.ts + Go rediskey/proxy_redis_keys.go）
// 跨后端契约：key 命名 + 锁 + Lua 必须各后端逐字一致（共库部署，运行态/路由版本互通）
// 全 qadmin: 前缀；运行态 stats Hash field=shardId(hostname_instance_pid)

#pragma once

#include <string>

namespace ProxyRedisKeys {

// ===== 前缀（单一来源，均以冒号结尾或裸前缀）=====
inline const std::string kProxyPrefix = "qadmin:proxy:";
inline const std::string kGroupMembersPrefix = "qadmin:proxy:group:members:";
inline const std::string kStatsPrefix = "qadmin:proxy:stats:";

// ===== 代理池核心 Key =====
// Hash: proxyId → JSON(ProxyStaticConfig)
inline const std::string kConfigs = "qadmin:proxy:configs";
// Hash: groupId → JSON(ProxyGroup)
inline const std::string kGroups = "qadmin:proxy:groups";
// Set: member = proxyId
inline std::string groupMembers(long gid) { return kGroupMembersPrefix + std::to_string(gid); }
// SCAN 通配符：分组成员
inline const std::string kGroupMembersPattern = "qadmin:proxy:group:members:*";
// String: 路由表版本号（管理后台每次更新 +1）
inline const std::string kRouteVersion = "qadmin:proxy:route:version";
// Hash: 运行时统计 per-context（field=shardId, value=JSON(ProxyRuntimeState), TTL 120s）
inline std::string stats(long proxyId, const std::string& ctx) {
  return kStatsPrefix + std::to_string(proxyId) + ":" + ctx;
}
// List: 健康检查历史（最多 50 条，7 天 TTL）
inline std::string healthHistory(long proxyId) {
  return "qadmin:proxy:health_history:" + std::to_string(proxyId);
}
// Pub/Sub channel: 配置变更通知广播
inline const std::string kConfigChangedChannel = "qadmin:proxy:config-changed";
// String: 健康检查 leader election 锁
inline const std::string kHealthCheckLock = "qadmin:proxy:health_check_lock";
// String "1" NX TTL: half_open 探测锁
inline std::string statsProbe(long proxyId, const std::string& ctx) {
  return kStatsPrefix + std::to_string(proxyId) + ":" + ctx + ":probe";
}
// SCAN 通配符 + probe 后缀
inline const std::string kStatsPattern = "qadmin:proxy:stats:*";
inline const std::string kStatsProbeSuffix = ":probe";

// ===== TLS 指纹缓存（对齐 TlsFingerprintKeys）=====
inline const std::string kTlsChangedChannel = "qadmin:tls_fp:changed";
inline const std::string kTlsVersionKey = "qadmin:tls_fp:version";

// ===== 压测任务（对齐 NestJS ProxyStressKeys，跨后端逐字一致）=====
// 任务 key 前缀（SCAN/strip 用，均以冒号结尾）
inline const std::string kStressTaskPrefix = "qadmin:proxy:stress:task:";
// Hash: {status,ticket,createdAt,proxyId,mode,result?,error?} — 任务元数据，任何 worker 可读，TTL 10min
inline std::string stressTask(const std::string& taskId) { return kStressTaskPrefix + taskId; }
inline std::string stressTenantTasks(int tenantId) {
  return "qadmin:proxy:stress:tenant:" + std::to_string(tenantId) + ":tasks";
}
// SCAN 通配符：所有任务
inline const std::string kStressTaskPattern = "qadmin:proxy:stress:task:*";
// Pub/Sub channel: 进度快照广播，SSE 订阅用
inline std::string stressProgress(const std::string& taskId) {
  return "qadmin:proxy:stress:progress:" + taskId;
}
// Pub/Sub channel: 跨 worker 停止信号，运行任务的 worker 订阅
inline std::string stressStop(const std::string& taskId) { return "qadmin:proxy:stress:stop:" + taskId; }
// Pub/Sub pattern: 停止信号通配（psubscribe 用）
inline const std::string kStressStopPattern = "qadmin:proxy:stress:stop:*";
// String: 活跃任务计数（INCR/DECR 原子操作，限制全局并发）
inline const std::string kStressActiveCount = "qadmin:proxy:stress:active_count";

constexpr int kStressTaskTtlSec = 10 * 60;      // 任务 Hash TTL 10min
constexpr int kStressActiveCountTtlSec = 30 * 60;  // active_count 兜底 TTL
constexpr int kStressMaxConcurrentTasks = 2;    // 全局并发上限

// ===== 代理池分布式锁（跨后端契约，逐字一致）=====
inline const std::string kMysqlSyncLock = "qadmin:proxy:mysql_sync";
inline const std::string kMainSyncLock = "qadmin:proxy:main_sync";
inline const std::string kGroupWriteLock = "qadmin:proxy:group_write_lock";
inline const std::string kSeedLock = "qadmin:lock:proxy:seed";
inline const std::string kReconcileLock = "qadmin:lock:proxy:reconcile";

// ===== TTL =====
constexpr int kHealthHistoryTtl = 7 * 24 * 60 * 60;  // 健康检查历史 7 天
constexpr int kHealthHistoryMax = 50;                // 健康检查历史最多 50 条
constexpr int kProbeTtlSec = 120;                    // half_open 探测锁 TTL
constexpr int kStatsTtlSec = 120;                    // 运行态 stats Hash TTL
constexpr long kMainSyncLockMs = 30000;              // 主表回写锁
constexpr long kGroupWriteLockMs = 10000;            // 分组写操作锁
constexpr long kSyncLockMs = 30000;                  // seed/reconcile 锁

// ===== Lua 脚本（逐字对齐 NestJS RELEASE_LOCK_LUA / RENEW_LOCK_LUA）=====
// compare-and-delete: 仅当锁 owner 匹配时才 DEL
inline const std::string kReleaseLockLua =
    "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('del',KEYS[1]) else return 0 end";
// compare-and-expire: 仅当锁 owner 匹配时才续租
inline const std::string kRenewLockLua =
    "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('expire',KEYS[1],ARGV[2]) else return 0 end";

}  // namespace ProxyRedisKeys
