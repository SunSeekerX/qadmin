import Foundation

// Redis Schema Registry —— 跨后端共享契约，逐字对齐 NestJS server/src/modules/sys_redis_keys.ts。
// 全 qadmin: 前缀、snake_case 段名。任何一处与 NestJS 不一致都会导致共库时登录态互不可见。
// 禁止在 service 中硬编码 key 字符串，新增 key 必须先在此注册。
enum RedisKeys {
    // Shared Go/Nest/Rust/Swift dirty hours, lease, version, retries and alert state.
    static func frontendPerformance(_ suffix: String) -> String { "qadmin:monitor:frontend:\(suffix)" }
    // ===== 验证码 =====
    static func captchaImg(_ uuid: String) -> String { "qadmin:captcha:\(uuid)" }

    // ===== 管理员会话 / 登录态 =====
    static func adminToken(_ userId: Int) -> String { "qadmin:admin:token:\(userId)" }
    static func adminTokens(_ userId: Int) -> String { "qadmin:admin:tokens:\(userId)" }
    static func adminSessionToken(_ userId: Int, _ sid: String) -> String { "\(adminSessionTokenPrefix):\(userId):\(sid)" }
    static func adminVersion(_ userId: Int) -> String { "qadmin:admin:version:\(userId)" }
    static func adminName(_ userId: Int) -> String { "qadmin:admin:name:\(userId)" }
    static func adminNickName(_ userId: Int) -> String { "qadmin:admin:nick_name:\(userId)" }
    static func adminDeptId(_ userId: Int) -> String { "qadmin:admin:dept_id:\(userId)" }
    static func adminDeptName(_ userId: Int) -> String { "qadmin:admin:dept_name:\(userId)" }
    static func adminPermissions(_ userId: Int) -> String { "qadmin:admin:permissions:\(userId)" }
    static func adminRoleKeys(_ userId: Int) -> String { "qadmin:admin:role_keys:\(userId)" }
    static func adminRoles(_ userId: Int) -> String { "qadmin:admin:roles:\(userId)" }
    static func adminCacheKeys(_ userId: Int) -> [String] {
        [adminName(userId), adminNickName(userId), adminDeptId(userId), adminDeptName(userId),
         adminPermissions(userId), adminRoleKeys(userId), adminRoles(userId)]
    }

    // ===== 防重复提交（逐字对齐 NestJS guards.ts:142 真值源 `repeat_submit:{userId}:{method}:{url}`，裸前缀非 qadmin:）=====
    // url 用 req.url.string（含 query），对齐 Express request.url。注：各后端 API 前缀不同，key 天然按后端隔离。
    static func repeatSubmit(_ uid: String, _ method: String, _ url: String) -> String { "repeat_submit:\(uid):\(method):\(url)" }

    // ===== 在线用户 =====
    static func adminOnline(_ userId: Int) -> String { "qadmin:admin:online:\(userId)" }
    static func adminOnlineSession(_ userId: Int, _ sessionId: String) -> String { "qadmin:admin:online:\(userId):\(sessionId)" }
    static func adminOnlinePattern(_ userId: Int) -> String { "qadmin:admin:online:\(userId):*" }
    // 全部在线用户 SCAN 模式（在线列表查询用，禁 KEYS）
    static let adminOnlineAllPattern = "qadmin:admin:online:*"
    // online key 前缀（强退时从 tokenKey 反解 userId 用）
    static let adminOnlinePrefix = "qadmin:admin:online:"

    // ===== 登录失败计数 =====
    static func loginAttempts(_ ip: String) -> String { "qadmin:admin:login_attempts:\(ip)" }

    // ===== 系统配置 / 字典缓存（SysKeyPrefix，对齐 NestJS SysKeys） =====
    static func config(_ configKey: String) -> String { "qadmin:sys:config:\(configKey)" }
    static let configPattern = "qadmin:sys:config:*"
    static func dict(_ dictType: String) -> String { "qadmin:sys:dict:\(dictType)" }
    static let dictPattern = "qadmin:sys:dict:*"
    static func webConfig(_ userId: Int) -> String { "qadmin:sys:web_config:\(userId)" }
    static func tableConfig(_ userId: Int, _ tableName: String) -> String { "qadmin:sys:table_config:\(userId):\(tableName)" }
    // List: Redis 内存采样快照（资源监控写入，最多 memSnapshotMax 条）
    static let redisMemSnapshot = "qadmin:sys:mem_snapshot"

    // ===== 缓存监控前缀（mon_cache 白名单类别，逐字对齐 NestJS AdminKeyPrefix/CaptchaKeyPrefix/SysKeyPrefix）=====
    // 故意不含运行态协同 key（workers/lock/repeat），见 MonCacheConstant
    static let captchaPrefix = "qadmin:captcha"
    static let adminTokenPrefix = "qadmin:admin:token"
    static let adminTokensPrefix = "qadmin:admin:tokens"
    static let adminSessionTokenPrefix = "qadmin:admin:session_token"
    static let adminVersionPrefix = "qadmin:admin:version"
    static let adminNamePrefix = "qadmin:admin:name"
    static let adminNickNamePrefix = "qadmin:admin:nick_name"
    static let adminDeptIdPrefix = "qadmin:admin:dept_id"
    static let adminDeptNamePrefix = "qadmin:admin:dept_name"
    static let adminPermissionsPrefix = "qadmin:admin:permissions"
    static let adminRoleKeysPrefix = "qadmin:admin:role_keys"
    static let adminRolesPrefix = "qadmin:admin:roles"
    static let adminOnlinePrefixName = "qadmin:admin:online"
    static let adminLoginAttemptsPrefix = "qadmin:admin:login_attempts"
    static let sysConfigPrefix = "qadmin:sys:config"
    static let sysDictPrefix = "qadmin:sys:dict"

    // ===== 性能诊断 CPU 采样跨 worker 指令总线（语言无关，对齐 NestJS DiagProfileKeys）=====
    static let diagProfileCmdChannel = "qadmin:diag:profile:cmd"
    static func diagProfileResult(_ requestId: String, _ workerId: String) -> String { "qadmin:diag:profile:result:\(requestId):\(workerId)" }

    // ===== 配置失效广播（ConfigSyncKeys，跨后端契约：INCR version + PUBLISH refresh） =====
    static let configVersion = "qadmin:config:version"
    static let configRefreshChannel = "qadmin:config:refresh"

    // ===== Worker 注册表（跨语言协同契约，对齐 Go/Rust/C#） =====
    static let workers = "qadmin:workers"
    static func workerHeartbeat(_ workerId: String) -> String { "qadmin:worker:\(workerId):heartbeat" }
    static func workerSnapshot(_ workerId: String, _ type: String) -> String { "qadmin:worker:\(workerId):snapshot:\(type)" }

    // ===== Cron 调度（跨后端契约，逐字对齐 NestJS CronKeys） =====
    static func cronWindowLock(_ jobId: Int, _ minuteBucket: Int) -> String { "qadmin:lock:cron:\(jobId):\(minuteBucket)" }
    // 禁止并发运行锁（concurrent='1'）：qadmin:lock:cron:running:{jobId}
    static func cronRunLock(_ jobId: Int) -> String { "qadmin:lock:cron:running:\(jobId)" }
    // 本端 misfire 补偿用，按语言分桶（本端用 swift），非跨端互斥
    static func cronLastTickMinute(_ jobId: Int) -> String { "qadmin:cron:lastTickMinute:swift:\(jobId)" }
}

// TTL（秒）。adminToken 用 Env.shared.tokenPeriod，其余固定。
enum RedisKeyTTL {
    static let captcha = 300            // 5 分钟
    static let loginAttempts = 3600     // 1 小时
    static let configCache = 86_400     // 24 小时（手动刷新仍可用，对齐 NestJS CONFIG_CACHE）
    static let dictCache = 86_400       // 24 小时（对齐 NestJS DICT_CACHE）
    static let workerHeartbeatMs = 30_000  // 心跳 TTL 30s（10s 续期）
    static let workerSnapshotSec = 60      // 快照 TTL 60s
    // Cron 锁 TTL（对齐 NestJS JobService WINDOW_LOCK_TTL_MS / RUN_LOCK_TTL_MS）
    static let cronWindowLockMs = 90_000      // 分钟桶锁 PX90s，不释放靠 TTL 过期
    static let cronRunLockMs = 3_600_000      // 禁止并发运行锁 PX1h
    static let diagProfileResultSec = 120     // 采样结果写回 TTL（对齐 NestJS DiagProfileKeyTTL.RESULT）
}

// 运行态容量限制（对齐 NestJS SysRedisKeyLimits）
enum SysRedisKeyLimits {
    static let memSnapshotMax = 168 // Redis 内存快照最多 168 条（每小时一次≈7天）
}
