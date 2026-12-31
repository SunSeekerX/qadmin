// Redis Schema Registry（对齐 NestJS server/src/modules/sys_redis_keys.ts）
// 所有 key 在此集中拼接，禁止在 handler/service 里硬编码 key 字符串
// 命名规则：qadmin:{域}:{语义}:{动态参数}，snake_case 段名
//
// 跨后端契约（逐字一致，差一字节即与 NestJS 互不可见）：
//   qadmin:admin:token:{userId}          单会话 token   String=JWT
//   qadmin:admin:tokens:{userId}         多会话 token   Set member=JWT
//   qadmin:admin:version:{userId}        密码版本号     String 整数
//   qadmin:admin:permissions:{userId}    权限缓存       String=JSON数组
//   qadmin:admin:role_keys:{userId}      角色键缓存     String=JSON数组
//   qadmin:admin:roles:{userId}          角色对象       String=JSON数组
//   qadmin:admin:name:{userId}           用户名
//   qadmin:admin:nick_name:{userId}      昵称
//   qadmin:admin:dept_id:{userId}        部门id
//   qadmin:admin:dept_name:{userId}      部门名
//   qadmin:admin:online:{userId}                  在线（旧格式，兼容）
//   qadmin:admin:online:{userId}:{sessionId}      在线（会话粒度）
//   qadmin:admin:login_attempts:{ip}     登录失败计数   EX 3600
//   qadmin:captcha:{uuid}                验证码         EX 300
//   qadmin:workers                       worker 注册 Hash
//   qadmin:worker:{workerId}:heartbeat   worker 心跳 PX 30000
//   qadmin:lock:cron:{jobId}:{minuteBucket}  cron 分钟桶锁
//   qadmin:cron:lastTickMinute:c:{jobId}     上次 tick 分钟（语言标签 c）

#ifndef QADMIN_REDIS_KEYS_H
#define QADMIN_REDIS_KEYS_H

// 调用方提供 char buf[size]；返回 buf 便于内联使用
// 这些函数把 key 写入调用方栈缓冲，不分配堆内存

char *rk_admin_token(char *buf, int size, long user_id);
char *rk_admin_tokens(char *buf, int size, long user_id);
#define RK_ADMIN_SESSION_TOKEN_PREFIX "qadmin:admin:session_token:"
char *rk_admin_session_token(char *buf, int size, long user_id, const char *sid);
char *rk_admin_version(char *buf, int size, long user_id);
char *rk_admin_permissions(char *buf, int size, long user_id);
char *rk_admin_role_keys(char *buf, int size, long user_id);
char *rk_admin_roles(char *buf, int size, long user_id);
char *rk_admin_name(char *buf, int size, long user_id);
char *rk_admin_nick_name(char *buf, int size, long user_id);
char *rk_admin_dept_id(char *buf, int size, long user_id);
char *rk_admin_dept_name(char *buf, int size, long user_id);
char *rk_admin_online(char *buf, int size, long user_id);
char *rk_admin_online_session(char *buf, int size, long user_id, const char *session_id);
char *rk_admin_online_pattern(char *buf, int size, long user_id);
// SCAN 模式：匹配全部用户 online key（在线列表聚合，对齐 NestJS AdminKeys.onlineAllPattern）
#define AdminKeys_online_all_pattern "qadmin:admin:online:*"
char *rk_admin_login_attempts(char *buf, int size, const char *ip);
char *rk_captcha(char *buf, int size, const char *uuid);

// 系统配置 / 字典缓存（对齐 NestJS SysKeys）
char *rk_sys_config(char *buf, int size, const char *config_key);
char *rk_sys_dict(char *buf, int size, const char *dict_type);
// SCAN 模式：全部配置 / 字典缓存 key
#define RK_SYS_CONFIG_PATTERN "qadmin:sys:config:*"
#define RK_SYS_DICT_PATTERN "qadmin:sys:dict:*"

// 配置同步（跨后端契约，与 Go/Rust/NestJS 逐字一致）
#define RK_CONFIG_VERSION "qadmin:config:version"
#define RK_CONFIG_REFRESH_CHANNEL "qadmin:config:refresh"

// 协同层（字面量 qadmin: 前缀，跨语言契约）
#define RK_WORKERS "qadmin:workers"
char *rk_worker_heartbeat(char *buf, int size, const char *worker_id);
char *rk_worker_snapshot(char *buf, int size, const char *worker_id, const char *type);
char *rk_cron_window_lock(char *buf, int size, long job_id, long minute_bucket);
// 禁止并发运行锁（concurrent='1' 时）：qadmin:lock:cron:running:{jobId} PX 3600000
// 对齐 NestJS CronKeys.runLock
char *rk_cron_run_lock(char *buf, int size, long job_id);
// 上次 tick 分钟（按语言分桶 :c:，本端 misfire 补偿用，非跨端互斥）
// 对齐 NestJS qadmin:cron:lastTickMinute:node:{jobId}（语言标签：c）
char *rk_cron_last_tick_minute(char *buf, int size, long job_id);

// 固定内置任务（资源采集等）tracker 分布式锁：qadmin:lock:cron:tracker:{name}
// 对齐 NestJS CronTrackerKeys.lock / Go CronTrackerLock，跨后端互斥
char *rk_cron_tracker_lock(char *buf, int size, const char *name);

// 公开端点限流（按 IP 计数，窗口内自增）
//   qadmin:admin:throttle:{scope}:{ip}  String counter EX ttl
char *rk_admin_throttle(char *buf, int size, const char *scope, const char *ip);

// Cron Tracker 共享状态（跨后端契约，与 NestJS/Go/Rust 逐字一致）
// Hash field=taskName value=JSON(LastRun {at,durationMs,success,error?})
#define RK_CRON_TRACKER_LAST_RUNS "qadmin:cron:last_runs"
// Set member=taskName（被监控页禁用的任务，fail-closed：读失败按禁用跳过）
#define RK_CRON_TRACKER_DISABLED "qadmin:cron:disabled"
// Hash field=taskName value=连续失败次数（整数串）
#define RK_CRON_TRACKER_FAILURES "qadmin:cron:failures"

// 系统资源采样（对齐 NestJS SysKeys.redisMemSnapshot）
// List: Redis 内存采样快照，最多 RK_MEM_SNAPSHOT_MAX 条
#define RK_SYS_MEM_SNAPSHOT "qadmin:sys:mem_snapshot"
// Redis 内存快照最多保留 168 条（每小时一次≈7天，对齐 NestJS SysRedisKeyLimits.MEM_SNAPSHOT_MAX）
#define RK_MEM_SNAPSHOT_MAX 168

// 诊断 CPU 采样指令总线（跨后端契约，对齐 NestJS DiagProfileKeys）
// Pub/Sub 频道：发起方广播采样指令（targets/requestId/seconds/top/raw）
#define RK_DIAG_PROFILE_CMD_CHANNEL "qadmin:diag:profile:cmd"
// String: 目标 worker 采样结果写回，发起方轮询取回后删除。EX RK_TTL_DIAG_PROFILE_RESULT
char *rk_diag_profile_result(char *buf, int size, const char *request_id, const char *worker_id);
// 采样结果 TTL（秒，对齐 NestJS DiagProfileKeyTTL.RESULT）
#define RK_TTL_DIAG_PROFILE_RESULT 120

// cron 锁/补偿窗口 TTL（毫秒，对齐 NestJS JobService）
#define RK_CRON_WINDOW_LOCK_TTL_MS 90000
#define RK_CRON_RUN_LOCK_TTL_MS 3600000

// TTL（秒）
#define RK_TTL_CAPTCHA 300
#define RK_TTL_LOGIN_ATTEMPTS 3600
// 配置/字典缓存 TTL（24 小时，手动刷新仍可用，对齐 NestJS DICT_CACHE/CONFIG_CACHE）
#define RK_TTL_CONFIG_CACHE 86400
#define RK_TTL_DICT_CACHE 86400
// worker 心跳 TTL 毫秒
#define RK_TTL_HEARTBEAT_MS 30000
#define RK_HEARTBEAT_RENEW_SEC 10
#define RK_TTL_SNAPSHOT_SEC 60

// ========== 代理池（biz proxy_pool，跨后端契约逐字一致）==========
// 路由表运行态：管理后台写后 INCR route:version + PUBLISH config-changed，各后端订阅方 reload
//   qadmin:proxy:configs                Hash field=proxyId value=JSON(ProxyStaticConfig)
//   qadmin:proxy:groups                 Hash field=groupId value=JSON(GroupCache)
//   qadmin:proxy:group:members:{gid}    Set member=proxyId
//   qadmin:proxy:route:version          String INCR 路由版本号
//   qadmin:proxy:config-changed         Pub/Sub 配置变更广播（payload=新版本号）
#define RK_PROXY_CONFIGS "qadmin:proxy:configs"
#define RK_PROXY_GROUPS "qadmin:proxy:groups"
#define RK_PROXY_GROUP_MEMBERS_PREFIX "qadmin:proxy:group:members:"
#define RK_PROXY_ROUTE_VERSION "qadmin:proxy:route:version"
#define RK_PROXY_CONFIG_CHANGED_CHANNEL "qadmin:proxy:config-changed"
// Set: 分组成员 key（gid 动态拼接）
char *rk_proxy_group_members(char *buf, int size, long group_id);

// 代理池分布式锁（跨后端契约，与 NestJS/Go/Rust 逐字一致）
//   qadmin:proxy:group_write_lock       分组写操作锁（PX 10s），token=compare-and-del 释放
#define RK_PROXY_GROUP_WRITE_LOCK "qadmin:proxy:group_write_lock"
#define RK_PROXY_GROUP_WRITE_LOCK_TTL_MS 10000

// 健康检查（跨后端契约，与 NestJS/Go/Rust 逐字一致）
//   qadmin:proxy:health_check_lock      健康检查 leader 选举锁（PX 动态 TTL），token=compare-and-del 释放
//   qadmin:proxy:health_history:{id}    List 健康检查历史（最多 50 条，7 天 TTL）；LPUSH 新条 + LTRIM 0..49 + EXPIRE
#define RK_PROXY_HEALTH_CHECK_LOCK "qadmin:proxy:health_check_lock"
// List: 健康检查历史 key（proxyId 动态拼接）
char *rk_proxy_health_history(char *buf, int size, long proxy_id);
// 健康历史最多保留 50 条（对齐 NestJS ProxyPoolKeyLimits.HEALTH_HISTORY_MAX）
#define RK_PROXY_HEALTH_HISTORY_MAX 50
// 健康历史 TTL（秒，7 天，对齐 NestJS ProxyPoolKeyTTL.HEALTH_HISTORY）
#define RK_TTL_PROXY_HEALTH_HISTORY (7 * 24 * 60 * 60)

// ========== 压测任务（biz proxy_pool，跨后端契约逐字一致）==========
// 对齐 NestJS proxy_redis_keys.ts ProxyStressKeys/ProxyStressKeyTTL/ProxyStressKeyLimits
//   qadmin:proxy:stress:task:{taskId}      Hash{status,ticket,createdAt,proxyId,mode,result?,error?} TTL 10min
//   qadmin:proxy:stress:progress:{taskId}  Pub/Sub 进度快照广播（SSE 订阅）
//   qadmin:proxy:stress:stop:{taskId}      Pub/Sub 跨 worker 停止信号
//   qadmin:proxy:stress:active_count       String INCR/DECR 全局活跃任务计数（限并发）
#define RK_PROXY_STRESS_ACTIVE_COUNT "qadmin:proxy:stress:active_count"
// Hash: 压测任务元数据 key（taskId 动态拼接）
char *rk_proxy_stress_task(char *buf, int size, const char *task_id);
// Pub/Sub: 进度快照 channel（taskId 动态拼接）
char *rk_proxy_stress_progress(char *buf, int size, const char *task_id);
// Pub/Sub: 停止信号 channel（taskId 动态拼接）
char *rk_proxy_stress_stop(char *buf, int size, const char *task_id);
// 任务 Hash TTL（秒，10 分钟，对齐 NestJS ProxyStressKeyTTL.TASK）
#define RK_TTL_PROXY_STRESS_TASK (10 * 60)
// active_count 兜底 TTL（秒，30 分钟，对齐 NestJS ACTIVE_COUNT_TTL）
#define RK_TTL_PROXY_STRESS_ACTIVE_COUNT (30 * 60)
// 全局并发上限（对齐 NestJS ProxyStressKeyLimits.MAX_CONCURRENT_TASKS）
#define RK_PROXY_STRESS_MAX_CONCURRENT 2

// ========== TLS 指纹配置（biz proxy_pool，跨后端契约逐字一致）==========
// 写后 INCR version + PUBLISH changed，各后端订阅方 reload 指纹缓存
//   qadmin:tls_fp:version     String INCR 指纹配置版本号
//   qadmin:tls_fp:changed     Pub/Sub 变更广播（payload=新版本号）
#define RK_TLS_FP_VERSION "qadmin:tls_fp:version"
#define RK_TLS_FP_CHANGED_CHANNEL "qadmin:tls_fp:changed"

// Native frontend monitor: dirty/revision no TTL; lease60s; alert_round24h;
// cleanup_round48h; retry sorted hour queue; rollup_errors/alert_states31d bounded hashes.
#define RK_FRONTEND_PREFIX "qadmin:monitor:frontend:"

#endif
