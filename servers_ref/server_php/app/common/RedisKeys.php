<?php

namespace app\common;

// Redis Schema Registry。禁止在 service 里硬编码 key 字符串
//
// 共存说明（关键）：
// - session/缓存/在线/验证码/配置/字典：逐字对齐 NestJS sys_redis_keys.ts（全 qadmin: 前缀、snake_case 段名），与 NestJS 共享运行态
//   [人工决策-2026-06-28 19:17:54] 原"裸前缀 admin:/sys:/captcha:"口径与 NestJS 代码不符，统一改为 qadmin: 全前缀对齐真值源
// - worker 注册表：qadmin:workers，与 Go/Rust/NestJS 在监控页一起显示
// - cron 分布式锁：qadmin:lock:cron:{name}，refactor 后的 NestJS 与本端共用，跨端恰好执行一次
class RedisKeys
{
    // dirty/revision persist; lease 60s; alert_round 1d; cleanup_round 2d;
    // retry and rollup_errors bounded to retained hours; alert_states max 10000, TTL31d.
    public const FRONTEND_PREFIX = 'qadmin:monitor:frontend:';
    // ========== 验证码 ==========
    public static function captchaImg(string $uuid): string { return "qadmin:captcha:$uuid"; }

    // ========== 管理员（qadmin: 前缀，逐字对齐 NestJS）==========
    public static function adminToken($uid): string { return "qadmin:admin:token:$uid"; }          // String: JWT
    public static function adminTokens($uid): string { return "qadmin:admin:tokens:$uid"; }         // Set: 旧多会话 token
    public static function adminSessionToken($uid, string $sid): string { return "qadmin:admin:session_token:$uid:$sid"; }
    public static function adminProfile($uid): array
    {
        return [
            self::adminName($uid), self::adminNickName($uid), self::adminDeptId($uid), self::adminDeptName($uid),
            self::adminPermissions($uid), self::adminRoleKeys($uid), self::adminRoles($uid),
        ];
    }
    public static function adminVersion($uid): string { return "qadmin:admin:version:$uid"; }       // String: 密码版本
    public static function adminName($uid): string { return "qadmin:admin:name:$uid"; }
    public static function adminNickName($uid): string { return "qadmin:admin:nick_name:$uid"; }
    public static function adminDeptId($uid): string { return "qadmin:admin:dept_id:$uid"; }
    public static function adminDeptName($uid): string { return "qadmin:admin:dept_name:$uid"; }
    public static function adminPermissions($uid): string { return "qadmin:admin:permissions:$uid"; } // String: JSON 数组
    public static function adminRoleKeys($uid): string { return "qadmin:admin:role_keys:$uid"; }       // String: JSON 数组
    public static function adminRoles($uid): string { return "qadmin:admin:roles:$uid"; }              // String: JSON 数组
    public static function adminOnline($uid): string { return "qadmin:admin:online:$uid"; }
    public static function adminOnlineSession($uid, string $sid): string { return "qadmin:admin:online:$uid:$sid"; }
    public static function adminOnlinePattern($uid): string { return "qadmin:admin:online:$uid:*"; }
    public static function adminLoginAttempts(string $ip): string { return "qadmin:admin:login_attempts:$ip"; }

    // 防重复提交（qadmin:admin:repeat 命名空间）
    public static function repeatSubmit($uid, string $method, string $url): string { return "qadmin:admin:repeat:$uid:$method:$url"; }

    // ========== 系统配置 / 字典（qadmin: 前缀，逐字对齐 NestJS）==========
    public static function sysConfig(string $configKey): string { return "qadmin:sys:config:$configKey"; }
    public static function sysDict(string $dictType): string { return "qadmin:sys:dict:$dictType"; }

    // ========== 配置同步（跨后端契约，与 NestJS/Go/Rust 逐字一致）==========
    const CONFIG_VERSION = 'qadmin:config:version';       // String: 配置版本号（INCR 广播用）
    const CONFIG_REFRESH = 'qadmin:config:refresh';       // Pub/Sub channel: 配置变更通知

    // ========== Worker Registry（Go 方案，跨端共享）==========
    const WORKERS = 'qadmin:workers';
    public static function workerHeartbeat(string $wid): string { return "qadmin:worker:$wid:heartbeat"; }
    public static function workerSnapshot(string $wid, string $type): string { return "qadmin:worker:$wid:snapshot:$type"; }

    // ========== 性能诊断 CPU 采样跨 worker 指令总线（语言无关，逐字对齐 NestJS DiagProfileKeys）==========
    const DIAG_PROFILE_CMD_CHANNEL = 'qadmin:diag:profile:cmd';   // Pub/Sub channel: 采样指令广播
    // String: JSON(采样结果)，目标 worker 采完写入，发起方轮询取回后删除
    public static function diagProfileResult(string $requestId, string $workerId): string { return "qadmin:diag:profile:result:$requestId:$workerId"; }

    // ========== 资源监控（Go/Rust 方案，跨端共享）==========
    const SYS_MEM_SNAPSHOT = 'qadmin:sys:mem_snapshot';   // List: redis 内存快照 JSON，LTRIM 到 MEM_SNAPSHOT_MAX
    const MEM_SNAPSHOT_MAX = 168;                         // 内存快照上限（对齐 NestJS，每小时一次约 7 天）

    // ========== 定时任务（cron 抢锁 + 状态）==========
    public static function cronLock(string $name): string { return "qadmin:lock:cron:$name"; }
    // cron tracker 锁：NestJS trackWithLock 统一用 qadmin:lock:cron:tracker:{name}（跨端互斥，全集群每周期只执行一次）
    public static function cronTrackerLock(string $name): string { return "qadmin:lock:cron:tracker:$name"; }
    const CRON_DISABLED = 'qadmin:cron:disabled';   // Set: 被禁用任务名
    const CRON_LAST_RUNS = 'qadmin:cron:last_runs';  // Hash: name -> JSON 最近执行（跨端契约，与 NestJS CronTrackerKeys.lastRuns 逐字一致）
    const CRON_FAILURES = 'qadmin:cron:failures';   // Hash: name -> 连续失败次数
    public static function cronLastTickMinute(string $lang, string $jobId): string { return "qadmin:cron:lastTickMinute:$lang:$jobId"; } // String: 某语言某任务最近一次 tick 的 minute bucket

    // ========== 代理池（biz/proxy_pool，qadmin:proxy: 前缀，逐字对齐 NestJS proxy_redis_keys.ts）==========
    // 跨后端契约：configs/groups/group:members 由所有后端共享，路由流量的后端(NestJS/Go)据此选路，
    // 本端写入后必须 INCR route version + PUBLISH config-changed，让路由后端重建路由表
    const PROXY_CONFIGS = 'qadmin:proxy:configs';                 // Hash: proxyId -> JSON(ProxyStaticConfig)
    const PROXY_GROUPS = 'qadmin:proxy:groups';                   // Hash: groupId -> JSON({id,name,status,transportConfig?})
    const PROXY_GROUP_MEMBERS_PREFIX = 'qadmin:proxy:group:members:';
    public static function proxyGroupMembers(int $gid): string { return self::PROXY_GROUP_MEMBERS_PREFIX . $gid; }    // Set: member=proxyId
    const PROXY_GROUP_MEMBERS_PATTERN = 'qadmin:proxy:group:members:*';
    const PROXY_ROUTE_VERSION = 'qadmin:proxy:route:version';     // String: 路由表版本号（写后 +1 广播）
    const PROXY_CONFIG_CHANGED_CHANNEL = 'qadmin:proxy:config-changed'; // Pub/Sub: 配置变更通知
    const PROXY_STATS_PREFIX = 'qadmin:proxy:stats:';            // Hash: 运行态 per shard（{id}:{ctx} -> field=shardId）
    const PROXY_STATS_PATTERN = 'qadmin:proxy:stats:*';
    const PROXY_STATS_PROBE_SUFFIX = ':probe';
    public static function proxyStatsKeys(int $proxyId): string { return "qadmin:proxy:stats_keys:$proxyId"; } // ZSet: 运行态 key 索引
    public static function proxyHealthHistory(int $id): string { return "qadmin:proxy:health_history:$id"; } // List: 健康历史（<=50, 7d TTL）
    const PROXY_HEALTH_CHECK_LOCK = 'qadmin:proxy:health_check_lock'; // String: 健康检查 leader 锁
    const TTL_PROXY_HEALTH_HISTORY = 604800;  // 7 天
    const PROXY_HEALTH_HISTORY_MAX = 50;

    // ClickHouse 写入 buffer（PHP 多 worker 无共享内存，故用 Redis List 跨 worker 聚合：多 worker RPUSH，
    // 单 flush 进程 LRANGE 批量写 CH 成功后 LTRIM 删除/失败保留。对齐 NestJS 进程内 ring buffer 语义）
    const PROXY_CH_REQUEST_BUFFER = 'qadmin:proxy:ch_request_buffer'; // List: 请求日志行 JSON
    const PROXY_CH_SWITCH_BUFFER = 'qadmin:proxy:ch_switch_buffer';   // List: 切换日志行 JSON
    const PROXY_CH_FLUSH_LOCK = 'qadmin:lock:proxy:ch_flush';         // String: flush leader 锁
    const PROXY_CH_REQUEST_BUFFER_MAX = 50000;  // 请求 buffer 上限（对齐 NestJS REQUEST_LOG_RING_LIMIT=50_000）
    const PROXY_CH_SWITCH_BUFFER_MAX = 5000;    // 切换 buffer 上限（对齐 NestJS SWITCH_LOG_BUFFER_LIMIT）
    const PROXY_CH_FLUSH_BATCH = 2000;          // 单次 flush 最多取出条数

    // 代理池分布式锁（跨后端契约，与 Go/Rust/NestJS 逐字一致）
    const PROXY_LOCK_SEED = 'qadmin:lock:proxy:seed';
    const PROXY_LOCK_RECONCILE = 'qadmin:lock:proxy:reconcile';
    const PROXY_LOCK_GROUP_WRITE = 'qadmin:proxy:group_write_lock';
    const TTL_PROXY_GROUP_WRITE_LOCK_MS = 10000;
    const TTL_PROXY_SYNC_LOCK_MS = 30000;

    // TLS 指纹配置
    const PROXY_TLS_FP_CHANGED_CHANNEL = 'qadmin:tls_fp:changed';
    const PROXY_TLS_FP_VERSION = 'qadmin:tls_fp:version';

    // 压测任务（本端实现：list+flag，与 NestJS pub/sub 等价；channel/active_count key 名保持契约）
    public static function proxyStressTask(string $taskId): string { return "qadmin:proxy:stress:task:$taskId"; }     // Hash: 任务元数据
    public static function proxyStressTenantTasks(int $tenantId): string { return "qadmin:proxy:stress:tenant:$tenantId:tasks"; }
    const PROXY_STRESS_TASK_PREFIX = 'qadmin:proxy:stress:task:';
    public static function proxyStressProgress(string $taskId): string { return "qadmin:proxy:stress:progress:$taskId"; } // List: 进度快照（SSE 轮询读）
    public static function proxyStressStop(string $taskId): string { return "qadmin:proxy:stress:stop:$taskId"; }         // String: 停止标志位
    const PROXY_STRESS_ACTIVE_COUNT = 'qadmin:proxy:stress:active_count'; // String: 活跃任务计数（INCR/DECR）
    const TTL_PROXY_STRESS_TASK = 600;          // 10 分钟
    const TTL_PROXY_STRESS_ACTIVE = 1800;       // 30 分钟兜底
    const PROXY_STRESS_MAX_CONCURRENT = 2;

    // ========== TTL（秒，除标注 MS）==========
    const TTL_CAPTCHA = 300;
    const TTL_LOGIN_ATTEMPTS = 3600;
    const TTL_DICT_CACHE = 86400;
    const TTL_CONFIG_CACHE = 86400;
    const TTL_API_LOG_CLEANUP_MS = 300000;  // infra/api_log 清理锁 TTL（对齐 NestJS JobLockTTL.API_LOG_CLEANUP_MS）
    const TTL_HEARTBEAT_MS = 30000;     // worker 心跳 TTL
    const HEARTBEAT_RENEW_MS = 10000;   // 心跳续期间隔
    const TTL_SNAPSHOT_SEC = 60;        // worker 快照
    const TTL_DIAG_PROFILE_RESULT = 120; // 诊断采样结果（对齐 NestJS DiagProfileKeyTTL.RESULT）
}
