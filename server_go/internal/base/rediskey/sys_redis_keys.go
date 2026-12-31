package rediskey

// Redis Schema Registry — 系统底座
// 所有系统底座 Redis key 在此定义，禁止在 service 中硬编码 key 字符串
// 所有 key 统一使用 qadmin: 前缀，对齐 NestJS sys_redis_keys.ts（llysc 模式）

import (
	"fmt"
	"strings"
	"time"
)

const GlobalPrefix = "qadmin:"
const AdminPrefix = GlobalPrefix + "admin:"
const CaptchaPrefix = GlobalPrefix + "captcha:"
const SysPrefix = GlobalPrefix + "sys:"

// 域前缀（派生自 GlobalPrefix，单一来源）— 供本包 const/func key 派生
const ConfigPrefix = GlobalPrefix + "config:"
const CronPrefix = GlobalPrefix + "cron:"
const LockCronPrefix = GlobalPrefix + "lock:cron:"
const DiagPrefix = GlobalPrefix + "diag:"

// ========== 验证码 (captcha) ==========

// CaptchaImg 验证码图片 — String: 验证码文本（对齐 NestJS CaptchaKeys.img）
func CaptchaImg(uuid string) string { return fmt.Sprintf("%s%s", CaptchaPrefix, uuid) }

// ========== 管理员 (admin) — 全部对齐 NestJS AdminKeys；统一从 AdminPrefix 派生（单一来源） ==========

// AdminToken 单会话 token — String: JWT token
func AdminToken(uid int) string { return fmt.Sprintf("%stoken:%d", AdminPrefix, uid) }

// AdminTokens 旧多会话 token 集合，仅用于兼容存量登录。
func AdminTokens(uid int) string { return fmt.Sprintf("%stokens:%d", AdminPrefix, uid) }

// AdminSessionToken 新多会话凭据按设备独立过期。
func AdminSessionToken(uid int, sessionID string) string {
	return fmt.Sprintf("%ssession_token:%d:%s", AdminPrefix, uid, sessionID)
}

// AdminVersion 密码版本 — String: 版本号（密码变更强制重登）
func AdminVersion(uid int) string { return fmt.Sprintf("%sversion:%d", AdminPrefix, uid) }

// AdminUserInfo 用户基本信息 — String: JSON
func AdminUserInfo(uid int) string { return fmt.Sprintf("%suserinfo:%d", AdminPrefix, uid) }

// AdminName 用户名 — String
func AdminName(uid int) string { return fmt.Sprintf("%sname:%d", AdminPrefix, uid) }

// AdminNickName 昵称 — String
func AdminNickName(uid int) string { return fmt.Sprintf("%snick_name:%d", AdminPrefix, uid) }

// AdminDeptID 部门 ID — String
func AdminDeptID(uid int) string { return fmt.Sprintf("%sdept_id:%d", AdminPrefix, uid) }

// AdminDeptName 部门名称 — String
func AdminDeptName(uid int) string { return fmt.Sprintf("%sdept_name:%d", AdminPrefix, uid) }

// AdminPermissions 权限标识列表 — String: JSON 数组
func AdminPermissions(uid int) string { return fmt.Sprintf("%spermissions:%d", AdminPrefix, uid) }

// AdminRoleKeys 角色标识列表 — String: JSON 数组
func AdminRoleKeys(uid int) string { return fmt.Sprintf("%srole_keys:%d", AdminPrefix, uid) }

// AdminRoles 角色对象列表 — String: JSON 数组
func AdminRoles(uid int) string { return fmt.Sprintf("%sroles:%d", AdminPrefix, uid) }

// AdminOnline 在线信息 — String: JSON (Logininfor + deptName + tokenId)
func AdminOnline(uid int) string { return fmt.Sprintf("%sonline:%d", AdminPrefix, uid) }

// AdminOnlinePrefix 在线信息 key 前缀
const AdminOnlinePrefix = AdminPrefix + "online:"

// AdminOnlineSession 在线信息（session 粒度）
func AdminOnlineSession(uid int, sessionID string) string {
	return fmt.Sprintf("%sonline:%d:%s", AdminPrefix, uid, sessionID)
}

// AdminOnlinePattern 某用户的所有在线 session key
func AdminOnlinePattern(uid int) string { return fmt.Sprintf("%sonline:%d:*", AdminPrefix, uid) }

// AdminOnlineAllPattern 所有在线用户 key（兼容旧单键 + session 粒度）
const AdminOnlineAllPattern = AdminPrefix + "online:*"

// AdminTokenPrefix token key 前缀 — 供 SCAN 模式匹配用
const AdminTokenPrefix = AdminPrefix + "token"

// AdminLoginAttempts 登录失败次数 — String: counter
func AdminLoginAttempts(ip string) string { return fmt.Sprintf("%slogin_attempts:%s", AdminPrefix, ip) }

// AdminRepeatSubmit 防重复提交 — String: JSON
func AdminRepeatSubmit(url string) string { return fmt.Sprintf("%srepeat:%s", AdminPrefix, url) }

// AdminThrottle 限流计数（per-IP） — String: counter
func AdminThrottle(ip string) string { return fmt.Sprintf("%sthrottle:%s", AdminPrefix, ip) }

// ========== 系统配置 (sys) — 对齐 NestJS SysKeys；统一从 SysPrefix 派生（单一来源） ==========

// SysConfig 系统配置 — String: 配置值（对齐 NestJS SysKeys.config）
func SysConfig(key string) string { return fmt.Sprintf("%sconfig:%s", SysPrefix, key) }

// SysDict 字典缓存 — String: JSON 数组（对齐 NestJS SysKeys.dict）
func SysDict(dictType string) string {
	// sys_dict_type.dict_type 使用大小写不敏感、忽略尾部空格的排序规则。
	return SysPrefix + "dict:" + strings.ToLower(strings.TrimRight(dictType, " "))
}

// SysConfigPattern SCAN 通配：全部配置缓存 key（对齐 NestJS SysKeys.configPattern）
const SysConfigPattern = SysPrefix + "config:*"

// SysDictPattern SCAN 通配：全部字典缓存 key（对齐 NestJS SysKeys.dictPattern）
const SysDictPattern = SysPrefix + "dict:*"

const SysDictVersion = SysPrefix + "dict_version"

// SysWebConfig Web 用户配置 — String: JSON
func SysWebConfig(uid int) string { return fmt.Sprintf("%sweb_config:%d", SysPrefix, uid) }

// SysTableConfig 表格列配置 — String: JSON
func SysTableConfig(uid int, tableName string) string {
	return fmt.Sprintf("%stable_config:%d:%s", SysPrefix, uid, tableName)
}

// SysMemSnapshot Redis 内存快照 — List: JSON snapshot
// 跨后端契约：与 NestJS SysKeys.redisMemSnapshot 逐字一致，资源监控历史全后端共享同一份
const SysMemSnapshot = SysPrefix + "mem_snapshot"

// ========== 配置同步（跨后端契约，与 NestJS/Rust 逐字一致）==========

// ConfigVersion 配置版本号 — String: INCR（跨进程广播用）
const ConfigVersion = ConfigPrefix + "version"

// ConfigRefreshChannel Pub/Sub channel: 配置变更通知
const ConfigRefreshChannel = ConfigPrefix + "refresh"

// ========== Cron 调度（跨后端契约，与 NestJS/Rust 等后端逐字一致）==========

// CronWindowLock mon_job 分钟桶锁 — String(owner token): qadmin:lock:cron:{jobId}:{minuteBucket}
// SET NX PX90s 不释放靠 TTL，全后端每分钟仅一个实例执行
func CronWindowLock(jobID int, minuteBucket int64) string {
	return fmt.Sprintf("%s%d:%d", LockCronPrefix, jobID, minuteBucket)
}

// CronRunLock mon_job 禁止并发运行锁 — String(owner token): qadmin:lock:cron:running:{jobId}
func CronRunLock(jobID int) string {
	return fmt.Sprintf("%srunning:%d", LockCronPrefix, jobID)
}

// CronLastTickMinute mon_job 上次 tick 分钟（按语言分桶，本端 misfire 补偿用，非跨端互斥）— String: minute 数字
func CronLastTickMinute(jobID int) string {
	return fmt.Sprintf("%slastTickMinute:go:%d", CronPrefix, jobID)
}

// CronGlobalOnceLock 按任务名的全后端每分钟单实例锁（proxy_cron 等）— String(owner token): qadmin:lock:cron:{jobName}:{unixMinute}
func CronGlobalOnceLock(jobName string, unixMinute int64) string {
	return fmt.Sprintf("%s%s:%d", LockCronPrefix, jobName, unixMinute)
}

// 固定内置任务锁已统一为 CronTrackerLock(name)（对齐 NestJS trackWithLock）；旧 qadmin:lock:job:* 命名空间已废弃

// ========== Worker Registry ==========

// Workers 所有 worker 注册信息 — Hash: field = workerID, value = JSON
const Workers = GlobalPrefix + "workers"

// WorkerHeartbeat worker 心跳 — String: "1"，带 TTL
func WorkerHeartbeat(workerID string) string {
	return fmt.Sprintf("%s%s:heartbeat", WorkerPrefix, workerID)
}

// WorkerPrefix worker 相关 key 前缀（供 SCAN 模式匹配用）
const WorkerPrefix = GlobalPrefix + "worker:"

// WorkerSnapshot worker 快照 — String: JSON
func WorkerSnapshot(workerID, snapshotType string) string {
	return fmt.Sprintf("%s%s:snapshot:%s", WorkerPrefix, workerID, snapshotType)
}

// ========== 性能诊断 CPU 采样跨 worker 指令总线（跨后端契约，与 NestJS/Rust 逐字一致）==========

// DiagProfileCmdChannel Pub/Sub 频道：采样指令广播
const DiagProfileCmdChannel = DiagPrefix + "profile:cmd"

// DiagProfileResult String: JSON(采样结果)，目标 worker 采完写入，发起方轮询取回后删除
func DiagProfileResult(requestID, workerID string) string {
	return fmt.Sprintf("%sprofile:result:%s:%s", DiagPrefix, requestID, workerID)
}

const TTLDiagProfileResult = 120 * time.Second // 采样结果 TTL

// ========== Cron Tracker 共享状态（跨后端契约，与 NestJS/Rust 逐字一致）==========

const (
	// CronTrackerLastRuns Hash: field=taskName, value=JSON(LastRun)
	CronTrackerLastRuns = CronPrefix + "last_runs"
	// CronTrackerDisabled Set: member=taskName（被禁用的任务）
	CronTrackerDisabled = CronPrefix + "disabled"
	// CronTrackerFailures Hash: field=taskName, value=integer string（连续失败次数）
	CronTrackerFailures = CronPrefix + "failures"
)

// CronTrackerLock 单个 tracker 任务分布式锁（对齐 NestJS CronTrackerKeys.lock）— String(owner token): qadmin:lock:cron:tracker:{name}
func CronTrackerLock(name string) string {
	return fmt.Sprintf("%stracker:%s", LockCronPrefix, name)
}

// ========== TTL 配置 ==========

const (
	TTLCaptcha      = 5 * time.Minute  // 验证码
	TTLAdminToken   = 24 * time.Hour   // 管理员 token（可通过 config 覆盖）
	TTLAdminOnline  = 24 * time.Hour   // 在线信息
	TTLLoginAttempt = 1 * time.Hour    // 登录失败计数
	TTLRepeatSubmit = 5 * time.Second  // 防重复提交
	TTLThrottle     = 60 * time.Second // 限流计数
	TTLDictCache    = 24 * time.Hour   // 字典缓存
	TTLConfigCache  = 24 * time.Hour   // 配置缓存
	TTLHeartbeat    = 30 * time.Second // Worker 心跳
	TTLSnapshot     = 60 * time.Second // Worker 快照
)

// 跨后端契约：与 NestJS SysRedisKeyLimits.MEM_SNAPSHOT_MAX 一致（每小时一次≈7天）
const SysRedisKeyLimitsMemSnapshotMax = 168

// API access configuration broadcasts and browser error replay IDs.
const APIAccessConfigChannel = "qadmin:monitor:api_access:config_updated"

const GoMemoryConfigChannel = "qadmin:monitor:go_memory:config_updated"
const GoMemoryConfigLock = "qadmin:monitor:go_memory:config_lock"
const GoMemoryRedisKeyTTL = 30 * time.Second

func ObservabilityClientEvent(hash string) string { return "qadmin:observability:client_event:" + hash }

const ObservabilityRedisKeyTTLClientEvent = 8 * 24 * time.Hour
const ObservabilityRedisKeyLimitsBatchEvents = 20

// Browser performance processing is shared by Go/Nest/Rust; state is bounded by dirty UTC hours and issue dimensions.
const FrontendDirtyKey = "qadmin:monitor:frontend:dirty"
const FrontendRevisionKey = "qadmin:monitor:frontend:revision"
const FrontendLeaseKey = "qadmin:monitor:frontend:lease"
const FrontendAlertRoundKey = "qadmin:monitor:frontend:alert_round"
const FrontendCleanupRoundKey = "qadmin:monitor:frontend:cleanup_round"
const FrontendRetryKey = "qadmin:monitor:frontend:retry"
const FrontendRollupErrorsKey = "qadmin:monitor:frontend:rollup_errors"
const FrontendAlertStatesKey = "qadmin:monitor:frontend:alert_states"

func ObservabilityClientThrottle(ip string) string {
	return "qadmin:observability:client_throttle:" + ip
}
