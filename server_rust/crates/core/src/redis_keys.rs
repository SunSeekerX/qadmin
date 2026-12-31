// Redis Schema Registry -- 系统底座
// 所有系统底座 Redis key 在此定义，禁止在 service 中硬编码 key 字符串
// key 命名规则：qadmin:{域}:{语义}:{动态参数}，snake_case 段名
// 注意：系统 key 留在 core 是因为 middleware crate 需要引用（避免循环依赖）

use const_format::concatcp;

// ========== 前缀常量 ==========
// 注：全部 key 用 concatcp! 从 PREFIX 派生，单一来源

pub const PREFIX: &str = "qadmin:";
pub const ADMIN_PREFIX: &str = concatcp!(PREFIX, "admin:");
pub const CAPTCHA_PREFIX: &str = concatcp!(PREFIX, "captcha:");
pub const SYS_PREFIX: &str = concatcp!(PREFIX, "sys:");
pub const CONFIG_PREFIX: &str = concatcp!(PREFIX, "config:");

// ========== TTL 常量（秒） ==========

pub const TTL_CAPTCHA: u64 = 300; // 5 分钟
pub const TTL_USER_TOKEN: u64 = 86400; // 24 小时
pub const TTL_USER_ONLINE: u64 = 86400; // 24 小时
pub const TTL_LOGIN_ATTEMPTS: u64 = 3600; // 1 小时
pub const TTL_DICT_CACHE: u64 = 86400; // 24 小时
pub const TTL_CONFIG_CACHE: u64 = 86400; // 24 小时
pub const TTL_REPEAT_SUBMIT: u64 = 5; // 5 秒
pub const TTL_THROTTLE: u64 = 60; // 60 秒
pub const TTL_HEARTBEAT: u64 = 30; // Worker 心跳
pub const TTL_SNAPSHOT: u64 = 60; // Worker 快照

// ========== 容量限制 ==========

// 跨后端契约：与 NestJS SysRedisKeyLimits.MEM_SNAPSHOT_MAX 一致（每小时一次约 7 天）
pub const MEM_SNAPSHOT_MAX: usize = 168;

// ========== 验证码 ==========

// 前缀（无尾冒号）：builder + 缓存监控目录共用
pub const CAPTCHA_KEY_PREFIX: &str = concatcp!(PREFIX, "captcha");

pub fn captcha(uuid: &str) -> String {
  format!("{CAPTCHA_KEY_PREFIX}:{uuid}")
}

// ========== Admin key 前缀（无尾冒号；builder + 缓存监控目录 CACHE_LIST 共用单一来源） ==========

pub const ADMIN_TOKEN_PREFIX: &str = concatcp!(ADMIN_PREFIX, "token");
pub const ADMIN_TOKENS_PREFIX: &str = concatcp!(ADMIN_PREFIX, "tokens");
pub const ADMIN_SESSION_TOKEN_PREFIX: &str = concatcp!(ADMIN_PREFIX, "session_token");
pub const ADMIN_VERSION_PREFIX: &str = concatcp!(ADMIN_PREFIX, "version");
pub const ADMIN_USERINFO_PREFIX: &str = concatcp!(ADMIN_PREFIX, "userinfo");
pub const ADMIN_NAME_PREFIX: &str = concatcp!(ADMIN_PREFIX, "name");
pub const ADMIN_NICK_NAME_PREFIX: &str = concatcp!(ADMIN_PREFIX, "nick_name");
pub const ADMIN_DEPT_ID_PREFIX: &str = concatcp!(ADMIN_PREFIX, "dept_id");
pub const ADMIN_DEPT_NAME_PREFIX: &str = concatcp!(ADMIN_PREFIX, "dept_name");
pub const ADMIN_PERMISSIONS_PREFIX: &str = concatcp!(ADMIN_PREFIX, "permissions");
pub const ADMIN_ROLE_KEYS_PREFIX: &str = concatcp!(ADMIN_PREFIX, "role_keys");
pub const ADMIN_ROLES_PREFIX: &str = concatcp!(ADMIN_PREFIX, "roles");
pub const ADMIN_ONLINE_KEY_PREFIX: &str = concatcp!(ADMIN_PREFIX, "online");
pub const ADMIN_LOGIN_ATTEMPTS_PREFIX: &str = concatcp!(ADMIN_PREFIX, "login_attempts");
pub const ADMIN_REPEAT_PREFIX: &str = concatcp!(ADMIN_PREFIX, "repeat");
pub const ADMIN_THROTTLE_PREFIX: &str = concatcp!(ADMIN_PREFIX, "throttle");

// online key 前缀（带尾冒号）— mon_online force_logout 用 starts_with 判新格式
pub const ADMIN_ONLINE_PREFIX: &str = concatcp!(ADMIN_PREFIX, "online:");

// ========== Admin 用户会话 ==========

pub fn admin_token(user_id: i64) -> String {
  format!("{ADMIN_TOKEN_PREFIX}:{user_id}")
}

pub fn admin_tokens(user_id: i64) -> String {
  format!("{ADMIN_TOKENS_PREFIX}:{user_id}")
}

pub fn admin_session_token(user_id: i64, session_id: &str) -> String {
  format!("{ADMIN_SESSION_TOKEN_PREFIX}:{user_id}:{session_id}")
}

pub fn admin_session_token_scan_pattern(user_id: i64) -> String {
  format!("{ADMIN_SESSION_TOKEN_PREFIX}:{user_id}:*")
}

pub fn admin_version(user_id: i64) -> String {
  format!("{ADMIN_VERSION_PREFIX}:{user_id}")
}

pub fn admin_userinfo(user_id: i64) -> String {
  format!("{ADMIN_USERINFO_PREFIX}:{user_id}")
}

pub fn admin_name(user_id: i64) -> String {
  format!("{ADMIN_NAME_PREFIX}:{user_id}")
}

pub fn admin_nick_name(user_id: i64) -> String {
  format!("{ADMIN_NICK_NAME_PREFIX}:{user_id}")
}

pub fn admin_dept_id(user_id: i64) -> String {
  format!("{ADMIN_DEPT_ID_PREFIX}:{user_id}")
}

pub fn admin_dept_name(user_id: i64) -> String {
  format!("{ADMIN_DEPT_NAME_PREFIX}:{user_id}")
}

pub fn admin_permissions(user_id: i64) -> String {
  format!("{ADMIN_PERMISSIONS_PREFIX}:{user_id}")
}

pub fn admin_role_keys(user_id: i64) -> String {
  format!("{ADMIN_ROLE_KEYS_PREFIX}:{user_id}")
}

pub fn admin_roles(user_id: i64) -> String {
  format!("{ADMIN_ROLES_PREFIX}:{user_id}")
}

pub fn admin_cache_keys(user_id: i64) -> Vec<String> {
  vec![
    admin_name(user_id), admin_nick_name(user_id),
    admin_dept_id(user_id), admin_dept_name(user_id),
    admin_permissions(user_id), admin_role_keys(user_id), admin_roles(user_id),
  ]
}

pub fn admin_online(user_id: i64) -> String {
  format!("{ADMIN_ONLINE_KEY_PREFIX}:{user_id}")
}

pub fn admin_online_session(user_id: i64, session_id: &str) -> String {
  format!("{ADMIN_ONLINE_KEY_PREFIX}:{user_id}:{session_id}")
}

// SCAN pattern: 某用户所有 online session
pub fn admin_online_scan_pattern(user_id: i64) -> String {
  format!("{ADMIN_ONLINE_KEY_PREFIX}:{user_id}:*")
}

// SCAN pattern: 所有在线用户（派生自 ADMIN_ONLINE_KEY_PREFIX，单一来源）
pub fn admin_online_scan_all() -> String {
  format!("{ADMIN_ONLINE_KEY_PREFIX}:*")
}

// ========== 登录尝试 ==========

pub fn admin_login_attempts(ip: &str) -> String {
  format!("{ADMIN_LOGIN_ATTEMPTS_PREFIX}:{ip}")
}

// ========== 防重复提交（对齐 NestJS AdminKeys.repeatSubmit） ==========

pub fn admin_repeat_submit(url: &str) -> String {
  format!("{ADMIN_REPEAT_PREFIX}:{url}")
}

// ========== 限流 ==========

pub fn admin_throttle(ip: &str) -> String {
  format!("{ADMIN_THROTTLE_PREFIX}:{ip}")
}

// ========== 系统配置（对齐 NestJS SysKeys） ==========

// 前缀（无尾冒号）：builder + 缓存监控目录共用
pub const SYS_CONFIG_PREFIX: &str = concatcp!(SYS_PREFIX, "config");

// Go 内存配置的固定频道和单个保存锁,与 Go/Nest 共用;不存储请求正文.
pub const GO_MEMORY_CONFIG_CHANNEL: &str = "qadmin:monitor:go_memory:config_updated";
pub const GO_MEMORY_CONFIG_LOCK: &str = "qadmin:monitor:go_memory:config_lock";
pub const GO_MEMORY_CONFIG_LOCK_TTL_MS: i64 = 30_000;
pub const SYS_DICT_PREFIX: &str = concatcp!(SYS_PREFIX, "dict");
pub const SYS_DICT_VERSION: &str = concatcp!(SYS_PREFIX, "dict_version");

// 跨后端契约：与 NestJS SysKeys.config 逐字一致
pub fn sys_config(key: &str) -> String {
  format!("{SYS_CONFIG_PREFIX}:{key}")
}

// 跨后端契约：与 NestJS SysKeys.dict 逐字一致
pub fn sys_dict(dict_type: &str) -> String {
  format!("{SYS_DICT_PREFIX}:{}", dict_type.trim_end_matches(' ').to_lowercase())
}

// String: JSON -- Web 用户配置
pub fn sys_web_config(user_id: i64) -> String {
  format!("{SYS_PREFIX}web_config:{user_id}")
}

// String: JSON -- 表格列配置
pub fn sys_table_config(user_id: i64, table_name: &str) -> String {
  format!("{SYS_PREFIX}table_config:{user_id}:{table_name}")
}

// Redis 内存快照 -- List: JSON snapshot
// 跨后端契约：与 NestJS SysKeys.redisMemSnapshot 逐字一致
pub const SYS_MEM_SNAPSHOT: &str = concatcp!(SYS_PREFIX, "mem_snapshot");

// ========== 配置同步（跨后端契约，与 NestJS/Go 逐字一致） ==========

pub fn config_version() -> &'static str {
  concatcp!(CONFIG_PREFIX, "version")
}
pub fn config_refresh_channel() -> &'static str {
  concatcp!(CONFIG_PREFIX, "refresh")
}

// ========== Worker Registry（跨后端契约，与 NestJS/Go 逐字一致） ==========

// Hash: field = workerId, value = JSON {lang,pid,hostname,startedAt,lastHeartbeat}
pub const WORKERS: &str = concatcp!(PREFIX, "workers");

// worker key 前缀（format! 派生单一来源）
pub const WORKER_PREFIX: &str = concatcp!(PREFIX, "worker:");

// String "1" 带 TTL：worker 心跳
pub fn worker_heartbeat(worker_id: &str) -> String {
  format!("{WORKER_PREFIX}{worker_id}:heartbeat")
}

// String JSON：worker 快照（process 等类型）
pub fn worker_snapshot(worker_id: &str, snapshot_type: &str) -> String {
  format!("{WORKER_PREFIX}{worker_id}:snapshot:{snapshot_type}")
}

// String JSON：最近一次 event loop 快照（全局键，跨端 dashboard 读取）
pub const WORKER_LAST_EVENT_LOOP_SNAPSHOT: &str = concatcp!(WORKER_PREFIX, "last_event_loop_snapshot");

// ========== Cron 调度（跨后端契约，与 NestJS/Go 逐字一致） ==========

// cron 锁/状态前缀（format! 派生单一来源）
pub const LOCK_CRON_PREFIX: &str = concatcp!(PREFIX, "lock:cron:");
pub const CRON_PREFIX: &str = concatcp!(PREFIX, "cron:");

// mon_job 分钟桶锁 -- SET NX PX90s，全后端每分钟仅一个实例执行
pub fn cron_window_lock(job_id: i32, minute_bucket: i64) -> String {
  format!("{LOCK_CRON_PREFIX}{job_id}:{minute_bucket}")
}

// mon_job 禁止并发运行锁
pub fn cron_run_lock(job_id: i32) -> String {
  format!("{LOCK_CRON_PREFIX}running:{job_id}")
}

// 上次 tick 分钟（按语言分桶，本端 misfire 补偿用，非跨端互斥）
pub fn cron_last_tick_minute(job_id: i32) -> String {
  format!("{CRON_PREFIX}lastTickMinute:rust:{job_id}")
}

// ========== 性能诊断 CPU 采样跨 worker 指令总线（跨后端契约，与 NestJS/Go 逐字一致） ==========

// diag key 前缀（concatcp!/format! 派生单一来源；须先于引用它的 DIAG_PROFILE_CMD_CHANNEL 定义）
pub const DIAG_PREFIX: &str = concatcp!(PREFIX, "diag:");

// Pub/Sub 频道：采样指令广播
pub const DIAG_PROFILE_CMD_CHANNEL: &str = concatcp!(DIAG_PREFIX, "profile:cmd");

// String: JSON(采样结果)，目标 worker 采完写入，发起方轮询取回后删除
pub fn diag_profile_result(request_id: &str, worker_id: &str) -> String {
  format!("{DIAG_PREFIX}profile:result:{request_id}:{worker_id}")
}

pub const TTL_DIAG_PROFILE_RESULT: u64 = 120; // 采样结果 TTL

// ========== Cron Tracker 共享状态（跨后端契约，与 NestJS/Go 逐字一致） ==========

// Hash: field=taskName, value=JSON(LastRun)
pub const CRON_TRACKER_LAST_RUNS: &str = concatcp!(CRON_PREFIX, "last_runs");
// Set: member=taskName（被禁用的任务）
pub const CRON_TRACKER_DISABLED: &str = concatcp!(CRON_PREFIX, "disabled");
// Hash: field=taskName, value=integer string（连续失败次数）
pub const CRON_TRACKER_FAILURES: &str = concatcp!(CRON_PREFIX, "failures");

// trackWithLock 单任务分布式锁（对齐 NestJS CronTrackerKeys.lock）— String(owner token): qadmin:lock:cron:tracker:{name}
pub fn cron_tracker_lock(name: &str) -> String {
  format!("{LOCK_CRON_PREFIX}tracker:{name}")
}

// ========== Job locks ==========
// 固定内置任务锁已统一为 cron_tracker_lock(name)（对齐 NestJS trackWithLock）；旧 qadmin:lock:job:* 命名空间已废弃

pub const API_ACCESS_CONFIG_CHANNEL:&str="qadmin:monitor:api_access:config_updated";
// Shared Go/Nest/Rust performance dirty-hour, commit and alert coordination.
pub const FRONTEND_OBSERVABILITY_PREFIX: &str = "qadmin:monitor:frontend:";
pub fn observability_client_event(hash:&str)->String{format!("qadmin:observability:client_event:{hash}")}
pub fn observability_client_throttle(ip:&str)->String{format!("qadmin:observability:client_throttle:{ip}")}
