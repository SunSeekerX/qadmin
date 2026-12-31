namespace QAdmin.Infrastructure.Redis;

// Redis Schema Registry。
// 鉴权/在线/验证码/配置缓存：逐字对齐 NestJS sys_redis_keys.ts（全 qadmin: 前缀、snake_case 段名），与 NestJS 共享登录态。
// [人工决策-2026-06-28 19:17:54] 原"裸前缀 admin:/sys:/captcha:"口径与 NestJS 代码不符，统一改为 qadmin: 全前缀对齐真值源。
// worker 注册：用 Go/Rust 的 qadmin: 体系，让 C# 作为 worker 出现。
public static class RedisKeys
{
    // Shared frontend telemetry state; no tenant-specific data is stored here.
    public const string FrontendDirty="qadmin:monitor:frontend:dirty";
    public const string FrontendRevision="qadmin:monitor:frontend:revision";
    public const string FrontendLease="qadmin:monitor:frontend:lease";
    public const string FrontendAlertRound="qadmin:monitor:frontend:alert_round";
    public const string FrontendCleanupRound="qadmin:monitor:frontend:cleanup_round";
    public const string FrontendRetry="qadmin:monitor:frontend:retry";
    public const string FrontendErrors="qadmin:monitor:frontend:rollup_errors";
    public const string FrontendAlertStates="qadmin:monitor:frontend:alert_states";
    public static string FrontendRate(string ip)=>"qadmin:monitor:frontend:rate:"+Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(ip)))[..32];
    // ===== 验证码 =====
    public static string CaptchaImg(string uuid) => $"qadmin:captcha:{uuid}";

    // ===== 管理员会话 / 登录态（qadmin: 前缀，逐字对齐 NestJS） =====
    public static string AdminToken(object uid) => $"qadmin:admin:token:{uid}";
    public static string AdminSessionToken(object uid, string sid) => $"qadmin:admin:session_token:{uid}:{sid}";
    public static string AdminTokens(object uid) => $"qadmin:admin:tokens:{uid}";
    public static string AdminVersion(object uid) => $"qadmin:admin:version:{uid}";
    public static string AdminName(object uid) => $"qadmin:admin:name:{uid}";
    public static string AdminNickName(object uid) => $"qadmin:admin:nick_name:{uid}";
    public static string AdminDeptId(object uid) => $"qadmin:admin:dept_id:{uid}";
    public static string AdminDeptName(object uid) => $"qadmin:admin:dept_name:{uid}";
    public static string AdminPermissions(object uid) => $"qadmin:admin:permissions:{uid}";
    public static string AdminRoleKeys(object uid) => $"qadmin:admin:role_keys:{uid}";
    public static string AdminRoles(object uid) => $"qadmin:admin:roles:{uid}";

    // ===== 在线用户 =====
    public const string AdminOnlinePrefix = "qadmin:admin:online:";
    public static string AdminOnline(object uid) => $"{AdminOnlinePrefix}{uid}";
    public static string AdminOnlineSession(object uid, string sid) => $"qadmin:admin:online:{uid}:{sid}";
    public static string AdminOnlinePattern(object uid) => $"qadmin:admin:online:{uid}:*";
    public const string AdminOnlineAllPattern = "qadmin:admin:online:*";

    // ===== 登录失败计数 / 防重复提交 =====
    public static string LoginAttempts(string ip) => $"qadmin:admin:login_attempts:{ip}";
    public static string RepeatSubmit(string urlKey) => $"qadmin:admin:repeat:{urlKey}";

    // ===== 系统配置 / 字典缓存（qadmin: 前缀，逐字对齐 NestJS） =====
    public static string SysConfig(string key) => $"qadmin:sys:config:{key}";
    public static string SysDict(string dictType) => $"qadmin:sys:dict:{dictType}";

    // List: Redis 内存采样快照（资源监控采集写入，最多 MemSnapshotMax 条），逐字对齐 NestJS SysKeys.redisMemSnapshot
    public const string RedisMemSnapshot = "qadmin:sys:mem_snapshot";

    // ===== 定时任务分布式锁（NestJS 字面量，多端互斥） =====
    public const string JobLockApiLogCleanup = "lock:job:apiLogCleanup";
    // cron 分布式锁（对齐 NestJS 跨后端契约）：qadmin:lock:cron:{jobId}:{分钟桶}，SET NX PX90000，不主动释放靠 TTL 过期
    public static string CronLock(object jobId, long minuteBucket) => $"qadmin:lock:cron:{jobId}:{minuteBucket}";
    public static string CronLastTickMinute(string lang, object jobId) => $"qadmin:cron:lastTickMinute:{lang}:{jobId}";

    // ===== 配置同步（跨后端契约，逐字对齐 NestJS ConfigSyncKeys） =====
    // String: 配置版本号（INCR 后 PUBLISH，跨进程广播让持 L1 缓存的后端失效）
    public const string ConfigVersion = "qadmin:config:version";
    // Pub/Sub channel: 配置变更通知
    public const string ConfigRefreshChannel = "qadmin:config:refresh";

    // ===== Worker 注册表（qadmin: 体系，对齐 Go/Rust） =====
    public const string Workers = "qadmin:workers";
    public static string WorkerHeartbeat(string workerId) => $"qadmin:worker:{workerId}:heartbeat";
    public static string WorkerSnapshot(string workerId, string type) => $"qadmin:worker:{workerId}:snapshot:{type}";

    // ===== 性能诊断 CPU 采样跨 worker 指令总线（语言无关，逐字对齐 NestJS DiagProfileKeys） =====
    // Pub/Sub channel：采样指令广播
    public const string DiagProfileCmdChannel = "qadmin:diag:profile:cmd";
    // String: JSON(采样结果)，目标 worker 采完写入，发起方轮询取回后删除
    public static string DiagProfileResult(string requestId, string workerId) => $"qadmin:diag:profile:result:{requestId}:{workerId}";
}

// ===== 代理池（biz/proxy，qadmin:proxy: 前缀，逐字对齐 NestJS proxy_redis_keys.ts 跨后端契约） =====
// C# 不转发代理流量、无内存路由引擎；写操作仍须维护 configs/groups/group:members 三套 Hash/Set +
// INCR route:version + PUBLISH config-changed，让 NestJS/Go/Rust 的路由引擎感知变更。
public static class ProxyKeys
{
    // Hash: field=proxyId → JSON(ProxyStaticConfig)
    public const string Configs = "qadmin:proxy:configs";
    // Hash: field=groupId → JSON({id,name,status,transportConfig?})
    public const string Groups = "qadmin:proxy:groups";
    // Set: member=proxyId
    public static string GroupMembers(object gid) => $"qadmin:proxy:group:members:{gid}";
    // String: 路由表版本号，每次配置变更 INCR
    public const string RouteVersion = "qadmin:proxy:route:version";
    // Pub/Sub: 配置变更通知，payload=新版本号字符串
    public const string ConfigChangedChannel = "qadmin:proxy:config-changed";
    // List: 健康检查历史（最多 50 条，7 天 TTL）
    public static string HealthHistory(object proxyId) => $"qadmin:proxy:health_history:{proxyId}";
    // String: 健康检查 leader election 锁
    public const string HealthCheckLock = "qadmin:proxy:health_check_lock";
    // 运行态 per-context 统计 Hash 前缀（SCAN 用）：qadmin:proxy:stats:{proxyId}:{ctx}
    public const string StatsPrefix = "qadmin:proxy:stats:";
    public static string StatsPattern(object proxyId) => $"qadmin:proxy:stats:{proxyId}:*";
    public static string StatsKeys(int proxyId) => $"qadmin:proxy:stats_keys:{proxyId}";
    public const string StatsProbeSuffix = ":probe";
    // 分组写操作分布式锁
    public const string GroupWriteLock = "qadmin:proxy:group_write_lock";
    public const string TlsVersion = "qadmin:tls_fp:version";
    public const string TlsChangedChannel = "qadmin:tls_fp:changed";
}

public static class ProxyKeyTtl
{
    public const int HealthHistorySeconds = 7 * 24 * 60 * 60; // 7 天
    public const int GroupWriteLockMs = 10_000;               // 10s
}

public static class ProxyKeyLimits
{
    public const int HealthHistoryMax = 50;
}

// ===== 压测任务（qadmin:proxy:stress:，Redis 存全部任务态，任何 worker 可服务 SSE/stop） =====
public static class ProxyStressKeys
{
    // Hash: { status, ticket, createdAt, proxyId, mode, result?, error? }
    public static string Task(string taskId) => $"qadmin:proxy:stress:task:{taskId}";
    public static string TenantTasks(int tenantId) => $"qadmin:proxy:stress:tenant:{tenantId}:tasks";
    public const string TaskPattern = "qadmin:proxy:stress:task:*";
    public const string TaskPrefix = "qadmin:proxy:stress:task:";
    // Pub/Sub: 进度快照广播，SSE 订阅
    public static string ProgressChannel(string taskId) => $"qadmin:proxy:stress:progress:{taskId}";
    // Pub/Sub: 跨 worker 停止信号
    public static string StopChannel(string taskId) => $"qadmin:proxy:stress:stop:{taskId}";
    public const string StopPattern = "qadmin:proxy:stress:stop:*";
    // String: 活跃任务计数（INCR/DECR）
    public const string ActiveCount = "qadmin:proxy:stress:active_count";
}

public static class ProxyStressKeyTtl
{
    public const int TaskSeconds = 10 * 60;        // 10 分钟
    public const int ActiveCountSeconds = 30 * 60; // 30 分钟
}

public static class ProxyStressKeyLimits
{
    public const int MaxConcurrentTasks = 2;
}

// TTL（秒）。
public static class RedisKeyTtl
{
    public const int Captcha = 300;
    public const int LoginAttempts = 3600;
    public const int DictCache = 86400;
    public const int ConfigCache = 86400;
    public const int WorkerHeartbeat = 30;
    public const int WorkerSnapshot = 60;
    public const int JobLockApiLogCleanupMs = 300_000;
    public const int DiagProfileResult = 120;
}

public static class RedisKeyLimits
{
    // Redis 内存快照最多保留 168 条（每小时一次≈7天），逐字对齐 NestJS SysRedisKeyLimits.MEM_SNAPSHOT_MAX
    public const int MemSnapshotMax = 168;
}
