package com.qadmin.shared

import java.time.Duration

// Redis Schema Registry —— 严格镜像 server_go/internal/base/rediskey/sys_redis_keys.go
// 全部 qadmin: 前缀，与 NestJS/Go/Rust 共享同一套 key（各端统一 qadmin: 前缀，登录态互通）。
// 禁止在 service 中硬编码 key 字符串，新增 key 必须在此注册。
object RedisKeys {
    val FRONTEND = com.qadmin.modules.monitor.frontend.FrontendEngine.Keys(
        "qadmin:monitor:frontend:dirty", "qadmin:monitor:frontend:revision", "qadmin:monitor:frontend:lease", "qadmin:monitor:frontend:alert_round",
        "qadmin:monitor:frontend:cleanup_round", "qadmin:monitor:frontend:retry", "qadmin:monitor:frontend:rollup_errors", "qadmin:monitor:frontend:alert_states", "qadmin:monitor:frontend:ingest_rate:")

    // ========== 验证码 ==========
    const val CAPTCHA_PREFIX = "qadmin:captcha"
    fun captchaImg(uuid: String) = "$CAPTCHA_PREFIX:$uuid"

    // ========== 管理员 ==========

    // 缓存监控前缀（对齐 NestJS AdminKeyPrefix，供 CacheService.getNames 使用）
    const val ADMIN_TOKEN_PREFIX = "qadmin:admin:token"
    const val ADMIN_SESSION_TOKEN_PREFIX = "qadmin:admin:session_token"
    const val ADMIN_TOKENS_PREFIX = "qadmin:admin:tokens"
    const val ADMIN_VERSION_PREFIX = "qadmin:admin:version"
    const val ADMIN_NAME_PREFIX = "qadmin:admin:name"
    const val ADMIN_NICK_NAME_PREFIX = "qadmin:admin:nick_name"
    const val ADMIN_DEPT_ID_PREFIX = "qadmin:admin:dept_id"
    const val ADMIN_DEPT_NAME_PREFIX = "qadmin:admin:dept_name"
    const val ADMIN_PERMISSIONS_PREFIX = "qadmin:admin:permissions"
    const val ADMIN_ROLE_KEYS_PREFIX = "qadmin:admin:role_keys"
    const val ADMIN_ROLES_PREFIX = "qadmin:admin:roles"
    const val ADMIN_ONLINE_PREFIX = "qadmin:admin:online"
    const val ADMIN_LOGIN_ATTEMPTS_PREFIX = "qadmin:admin:login_attempts"

    fun adminToken(uid: Int) = "$ADMIN_TOKEN_PREFIX:$uid"               // 单会话 token(String)
    fun adminSessionToken(uid: Int, sid: String) = "$ADMIN_SESSION_TOKEN_PREFIX:$uid:$sid"
    fun adminTokens(uid: Int) = "$ADMIN_TOKENS_PREFIX:$uid"             // 旧多会话 token(Set)
    fun adminVersion(uid: Int) = "$ADMIN_VERSION_PREFIX:$uid"           // 密码版本号
    fun adminName(uid: Int) = "$ADMIN_NAME_PREFIX:$uid"
    fun adminNickName(uid: Int) = "$ADMIN_NICK_NAME_PREFIX:$uid"
    fun adminDeptId(uid: Int) = "$ADMIN_DEPT_ID_PREFIX:$uid"
    fun adminDeptName(uid: Int) = "$ADMIN_DEPT_NAME_PREFIX:$uid"
    fun adminPermissions(uid: Int) = "$ADMIN_PERMISSIONS_PREFIX:$uid"   // JSON 数组
    fun adminRoleKeys(uid: Int) = "$ADMIN_ROLE_KEYS_PREFIX:$uid"        // JSON 数组
    fun adminRoles(uid: Int) = "$ADMIN_ROLES_PREFIX:$uid"              // JSON 数组
    fun adminCacheKeys(uid: Int) = listOf(
        adminName(uid), adminNickName(uid), adminDeptId(uid), adminDeptName(uid),
        adminPermissions(uid), adminRoleKeys(uid), adminRoles(uid),
    )
    fun adminOnlineSession(uid: Int, sessionId: String?) =
        if (sessionId.isNullOrEmpty()) "$ADMIN_ONLINE_PREFIX:$uid" else "$ADMIN_ONLINE_PREFIX:$uid:$sessionId"
    fun adminOnlinePattern(uid: Int) = "$ADMIN_ONLINE_PREFIX:$uid:*"
    const val ADMIN_ONLINE_ALL_PATTERN = ADMIN_ONLINE_PREFIX + ":*"
    fun adminLoginAttempts(ip: String) = "$ADMIN_LOGIN_ATTEMPTS_PREFIX:$ip"
    fun adminRepeatSubmit(key: String) = "qadmin:admin:repeat:$key"
    fun throttle(ip: String) = "qadmin:throttle:$ip"                  // 全局限流计数

    // ========== 系统配置 / 字典 ==========
    const val SYS_CONFIG_PREFIX = "qadmin:sys:config"
    const val SYS_DICT_PREFIX = "qadmin:sys:dict"
    fun sysConfig(key: String) = "$SYS_CONFIG_PREFIX:$key"
    fun sysDict(dictType: String) = "$SYS_DICT_PREFIX:$dictType"
    const val SYS_MEM_SNAPSHOT = "qadmin:sys:mem_snapshot"

    // ========== 配置同步（跨后端契约，与 NestJS/Go/Rust 逐字一致）==========
    const val CONFIG_VERSION = "qadmin:config:version"                 // String: 配置版本号(INCR，跨进程广播用)
    const val CONFIG_REFRESH_CHANNEL = "qadmin:config:refresh"         // Pub/Sub channel: 配置变更通知

    // ========== 性能诊断 CPU 采样总线（跨后端契约，与 NestJS DiagProfileKeys / java SysRedisKeys 逐字一致）==========
    // Pub/Sub channel：采样指令广播（载荷 JSON {requestId,targets,seconds,top,raw,wid}）
    const val DIAG_PROFILE_CMD_CHANNEL = "qadmin:diag:profile:cmd"
    // String：JSON 采样结果，目标 worker 采完写入，发起方轮询取回后删除（TTL 120s 兜底）
    fun diagProfileResult(requestId: String, workerId: String) = "qadmin:diag:profile:result:$requestId:$workerId"
    val TTL_DIAG_PROFILE_RESULT: Duration = Duration.ofSeconds(120)

    // ========== Worker Registry ==========
    const val WORKERS = "qadmin:workers"                               // Hash: field=workerID, value=JSON
    fun workerHeartbeat(workerId: String) = "qadmin:worker:$workerId:heartbeat"
    fun workerSnapshot(workerId: String, type: String) = "qadmin:worker:$workerId:snapshot:$type"
    const val WORKER_PREFIX = "qadmin:worker:"

    // ========== 分布式锁 / Cron ==========
    // 注意 apiLogCleanup 锁无 qadmin: 前缀（对齐 NestJS，保证与其互斥）
    const val LOCK_API_LOG_CLEANUP = "lock:job:apiLogCleanup"
    const val LOCK_CRON_TABLE_SIZES = "qadmin:lock:cron:monitor.collectTableSizes"
    const val LOCK_CRON_REDIS_MEMORY = "qadmin:lock:cron:monitor.collectRedisMemory"

    // 动态定时任务抢锁（全端方案A：分钟粒度，NX PX90s，相同字面量保证全局只跑一次）
    // [人工决策-2026-06-14 04:46:46] 定时任务全端从 Bull 改分布式锁调度
    fun cronJobLock(jobId: Int, unixMinute: Long) = "qadmin:lock:cron:$jobId:$unixMinute"
    // 禁止并发运行锁（concurrent='1' 时持有，防止同一任务重叠执行；对齐 NestJS CronKeys.runLock）
    fun cronRunLock(jobId: Int) = "qadmin:lock:cron:running:$jobId"
    // 上次 tick 分钟记录（按语言分桶 :kotlin:，misfire 补偿用，非跨端互斥；对齐 NestJS CronKeys.lastTickMinute 的 :node: 规律）
    fun cronLastTickMinute(jobId: Int) = "qadmin:cron:lastTickMinute:kotlin:$jobId"

    // ========== TTL ==========
    val TTL_CAPTCHA: Duration = Duration.ofMinutes(5)
    val TTL_LOGIN_ATTEMPT: Duration = Duration.ofHours(1)
    val TTL_DICT_CACHE: Duration = Duration.ofHours(24)
    val TTL_CONFIG_CACHE: Duration = Duration.ofHours(24)
    val TTL_HEARTBEAT: Duration = Duration.ofSeconds(30)
    val TTL_SNAPSHOT: Duration = Duration.ofSeconds(60)
    val TTL_THROTTLE: Duration = Duration.ofSeconds(60)              // 限流窗口
    const val THROTTLE_LIMIT = 6000L                                  // 60s 内上限（对齐 NestJS ThrottlerGuard）

    const val MEM_SNAPSHOT_MAX = 168L  // 对齐 NestJS（每小时一次约 7 天；多后端共写同一 List 须一致）
}
