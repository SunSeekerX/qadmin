// Redis Schema Registry — 逐字对齐 NestJS server/src/modules/sys_redis_keys.ts
// 全 qadmin: 前缀 + snake_case 段名，与 NestJS/Go/Rust/C# 共享登录态
// 新增 key 必须在此注册，禁止在 service 中硬编码 key 字符串

#pragma once

#include <string>

namespace RedisKeys {

// ===== 验证码 =====
inline std::string captcha(const std::string& uuid) { return "qadmin:captcha:" + uuid; }

// ===== 系统配置 / 字典缓存（对齐 NestJS SysKeys）=====
inline std::string sysConfig(const std::string& configKey) { return "qadmin:sys:config:" + configKey; }
inline const std::string kSysConfigPattern = "qadmin:sys:config:*";
inline std::string sysDict(const std::string& dictType) { return "qadmin:sys:dict:" + dictType; }
inline const std::string kSysDictPattern = "qadmin:sys:dict:*";

// ===== 配置同步（跨后端契约，与 NestJS ConfigSyncKeys 逐字一致）=====
inline const std::string kConfigVersion = "qadmin:config:version";
inline const std::string kConfigRefreshChannel = "qadmin:config:refresh";

// ===== UI 偏好缓存（对齐 NestJS SysKeys webConfig/tableConfig）=====
inline std::string webConfig(long userId) { return "qadmin:sys:web_config:" + std::to_string(userId); }
inline std::string tableConfig(long userId, const std::string& tableName) {
  return "qadmin:sys:table_config:" + std::to_string(userId) + ":" + tableName;
}

// ===== 管理员会话 / 登录态 =====
inline std::string adminToken(long userId) { return "qadmin:admin:token:" + std::to_string(userId); }
inline std::string adminTokens(long userId) { return "qadmin:admin:tokens:" + std::to_string(userId); }
inline const std::string kAdminSessionTokenPrefix = "qadmin:admin:session_token:";
inline std::string adminSessionToken(long userId, const std::string& sid) {
  return kAdminSessionTokenPrefix + std::to_string(userId) + ":" + sid;
}
inline std::string adminVersion(long userId) { return "qadmin:admin:version:" + std::to_string(userId); }
inline std::string adminName(long userId) { return "qadmin:admin:name:" + std::to_string(userId); }
inline std::string adminNickName(long userId) { return "qadmin:admin:nick_name:" + std::to_string(userId); }
inline std::string adminDeptId(long userId) { return "qadmin:admin:dept_id:" + std::to_string(userId); }
inline std::string adminDeptName(long userId) { return "qadmin:admin:dept_name:" + std::to_string(userId); }
inline std::string adminPermissions(long userId) { return "qadmin:admin:permissions:" + std::to_string(userId); }
inline std::string adminRoleKeys(long userId) { return "qadmin:admin:role_keys:" + std::to_string(userId); }
inline std::string adminRoles(long userId) { return "qadmin:admin:roles:" + std::to_string(userId); }

// ===== 在线用户 =====
inline std::string adminOnline(long userId) { return "qadmin:admin:online:" + std::to_string(userId); }
inline std::string adminOnlineSession(long userId, const std::string& sid) {
  return "qadmin:admin:online:" + std::to_string(userId) + ":" + sid;
}
inline std::string adminOnlinePattern(long userId) { return "qadmin:admin:online:" + std::to_string(userId) + ":*"; }
// SCAN 模式：匹配全部用户 online key（在线列表聚合，对齐 NestJS onlineAllPattern）
inline const std::string kAdminOnlineAllPattern = "qadmin:admin:online:*";
inline const std::string kAdminOnlinePrefix = "qadmin:admin:online";

// ===== 登录失败计数 =====
inline std::string loginAttempts(const std::string& ip) { return "qadmin:admin:login_attempts:" + ip; }

// 租户注册限流（对齐 NestJS @Throttle(5/60s)，按 IP 计数，本端本地防滥用）
inline std::string tenantRegisterThrottle(const std::string& ip) {
  return "qadmin:throttle:tenant_register:" + ip;
}

// ===== Worker 注册表（跨语言协同契约）=====
inline const std::string kWorkers = "qadmin:workers";
inline std::string workerHeartbeat(const std::string& workerId) { return "qadmin:worker:" + workerId + ":heartbeat"; }
inline std::string workerSnapshot(const std::string& workerId, const std::string& type) {
  return "qadmin:worker:" + workerId + ":snapshot:" + type;
}

// ===== Cron 分布式锁（跨后端契约）=====
inline std::string cronLock(long jobId, long minuteBucket) {
  return "qadmin:lock:cron:" + std::to_string(jobId) + ":" + std::to_string(minuteBucket);
}
// 禁止并发运行锁（对齐 NestJS CronKeys.runLock）
inline std::string cronRunLock(long jobId) { return "qadmin:lock:cron:running:" + std::to_string(jobId); }
// 本端 misfire 补偿用，lang 段用本语言名 cpp
inline std::string cronLastTickMinute(long jobId) {
  return "qadmin:cron:lastTickMinute:cpp:" + std::to_string(jobId);
}
// 固定内置任务（资源采集等）分布式锁，对齐 NestJS CronTrackerKeys.lock — qadmin:lock:cron:tracker:{name}
inline std::string cronTrackerLock(const std::string& name) { return "qadmin:lock:cron:tracker:" + name; }

// ===== 性能诊断 CPU 采样跨 worker 指令总线（语言无关，对齐 NestJS DiagProfileKeys）=====
inline const std::string kDiagProfileCmdChannel = "qadmin:diag:profile:cmd";
inline std::string diagProfileResult(const std::string& requestId, const std::string& workerId) {
  return "qadmin:diag:profile:result:" + requestId + ":" + workerId;
}

// ===== 资源监控 Redis 内存采样快照（List，对齐 NestJS SysKeys.redisMemSnapshot）=====
inline const std::string kRedisMemSnapshot = "qadmin:sys:mem_snapshot";

// Shared native frontend core: dirty/revision persist; lease60s; alert_round24h;
// cleanup_round48h; retry sorted hour queue; rollup_errors/alert_states31d bounded hashes.
inline const std::string kFrontendPrefix = "qadmin:monitor:frontend:";

// ===== TTL（秒）=====
constexpr int kCaptchaTtl = 300;
constexpr int kLoginAttemptsTtl = 3600;
constexpr int kConfigCacheTtl = 86400;  // 配置/字典缓存 24h（手动刷新仍可用，对齐 NestJS CONFIG_CACHE/DICT_CACHE）
constexpr int kWorkerHeartbeatMs = 30000;  // 心跳 TTL 30s（10s 续期）
constexpr int kWorkerSnapshotTtl = 60;
constexpr int kDiagProfileResultTtl = 120;     // 采样结果 TTL（对齐 NestJS DiagProfileKeyTTL.RESULT）
constexpr int kMemSnapshotMax = 168;           // Redis 内存快照最多 168 条（每小时一次≈7 天，对齐 SysRedisKeyLimits.MEM_SNAPSHOT_MAX）

}  // namespace RedisKeys
