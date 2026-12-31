package com.qadmin.shared;

import java.time.Duration;
import java.util.List;

// Redis key 集中注册（禁止 service 硬编码 key）
// 鉴权/会话/配置/字典 key 一律逐字对齐 NestJS sys_redis_keys.ts（全 qadmin: 前缀、snake_case 段名），与生产主力 NestJS 共享会话
// [人工决策-2026-06-28 19:17:54] 原"裸前缀(admin:/sys:/captcha:)"口径与 NestJS 代码不符，统一改为 qadmin: 全前缀对齐真值源
// worker 注册 key 同样 qadmin: 前缀（与 Go/Rust 同一 hash，供监控页聚合）
public final class SysRedisKeys {
  public static final com.qadmin.modules.monitor.frontend.FrontendEngine.Keys FRONTEND = new com.qadmin.modules.monitor.frontend.FrontendEngine.Keys(
      "qadmin:monitor:frontend:dirty","qadmin:monitor:frontend:revision","qadmin:monitor:frontend:lease","qadmin:monitor:frontend:alert_round","qadmin:monitor:frontend:cleanup_round","qadmin:monitor:frontend:retry","qadmin:monitor:frontend:rollup_errors","qadmin:monitor:frontend:alert_states","qadmin:monitor:frontend:ingest_rate:");

  private SysRedisKeys() {}

  // ========== 验证码 ==========
  // qadmin:captcha:{uuid} -> 验证码文本
  public static String captcha(String uuid) { return "qadmin:captcha:" + uuid; }

  // ========== 管理员会话（qadmin: 前缀，逐字对齐 NestJS） ==========
  // 单会话 token（String=JWT）
  public static String adminToken(int uid) { return "qadmin:admin:token:" + uid; }
  public static final String ADMIN_SESSION_TOKEN_PREFIX = "qadmin:admin:session_token";
  public static String adminSessionToken(int uid, String sid) { return ADMIN_SESSION_TOKEN_PREFIX + ":" + uid + ":" + sid; }
  // 旧多会话 token（Set，member=JWT）
  public static String adminTokens(int uid) { return "qadmin:admin:tokens:" + uid; }
  // 密码版本（String）
  public static String adminVersion(int uid) { return "qadmin:admin:version:" + uid; }
  // 用户名/昵称/部门
  public static String adminUserName(int uid) { return "qadmin:admin:name:" + uid; }
  public static String adminNickName(int uid) { return "qadmin:admin:nick_name:" + uid; }
  public static String adminDeptId(int uid) { return "qadmin:admin:dept_id:" + uid; }
  public static String adminDeptName(int uid) { return "qadmin:admin:dept_name:" + uid; }
  // 权限标识/角色标识/角色对象（String=JSON 数组）
  public static String adminPermissions(int uid) { return "qadmin:admin:permissions:" + uid; }
  public static String adminRoleKeys(int uid) { return "qadmin:admin:role_keys:" + uid; }
  public static String adminRoles(int uid) { return "qadmin:admin:roles:" + uid; }
  public static List<String> adminCacheKeys(int uid) {
    return List.of(adminUserName(uid), adminNickName(uid), adminDeptId(uid), adminDeptName(uid),
        adminPermissions(uid), adminRoleKeys(uid), adminRoles(uid));
  }
  // 在线信息：单键 + session 粒度（String=JSON AdminOnlineFields）
  public static final String ADMIN_ONLINE_PREFIX = "qadmin:admin:online:";
  public static String adminOnline(int uid) { return ADMIN_ONLINE_PREFIX + uid; }
  public static String adminOnlineSession(int uid, String sid) { return ADMIN_ONLINE_PREFIX + uid + ":" + sid; }
  public static String adminOnlineUserPattern(int uid) { return ADMIN_ONLINE_PREFIX + uid + ":*"; }
  public static final String ADMIN_ONLINE_ALL_PATTERN = "qadmin:admin:online:*";
  // 登录失败计数（String counter）
  public static String adminLoginAttempts(String ip) { return "qadmin:admin:login_attempts:" + ip; }
  // 租户自助注册限流计数（按 IP，String counter，60s 窗口，对齐 NestJS @Throttle 5/60s）
  public static String tenantRegisterThrottle(String ip) { return "qadmin:admin:tenant_register_throttle:" + ip; }
  // 防重复提交（String=JSON）
  public static String adminRepeat(String url) { return "qadmin:admin:repeat:" + url; }

  // ========== 系统配置 / 字典（qadmin: 前缀，逐字对齐 NestJS） ==========
  public static String sysConfig(String configKey) { return "qadmin:sys:config:" + configKey; }
  public static final String SYS_CONFIG_PATTERN = "qadmin:sys:config:*";
  public static String sysDict(String dictType) { return "qadmin:sys:dict:" + dictType; }
  public static final String SYS_DICT_PATTERN = "qadmin:sys:dict:*";

  // ========== 配置同步（跨后端契约，与 NestJS/Go/Rust 逐字一致） ==========
  // 改配置后 INCR version 再 PUBLISH，让持 L1 内存缓存的他端(NestJS)失效
  public static final String CONFIG_VERSION = "qadmin:config:version";          // String，INCR 版本号
  public static final String CONFIG_REFRESH_CHANNEL = "qadmin:config:refresh";  // Pub/Sub channel，载荷=版本号

  // ========== 分布式锁 / cron 调度 ==========
  // [人工决策-2026-06-14 04:46:46] 定时任务全端改分布式锁调度：锁 key qadmin:lock:cron:{jobId}:{unixMinute}
  // NX PX90s 分钟粒度，全端(NestJS/Go/Rust/Python/PHP/Java)互斥，某 job 的某一分钟只有一个后端执行
  public static String cronLock(String jobId, long unixMinute) {
    return "qadmin:lock:cron:" + jobId + ":" + unixMinute;
  }
  public static String cronLastTickMinute(String lang, int jobId) {
    return "qadmin:cron:lastTickMinute:" + lang + ":" + jobId;
  }
  // 禁止并发运行锁：qadmin:lock:cron:running:{jobId}，防长任务跨分钟重入（对齐 NestJS CronKeys.runLock）
  // 与 windowLock(分钟桶互斥) 是两层锁：windowLock 保证某分钟全端只一个实例执行，runLock 保证 concurrent='1' 的 job 不并发重入
  public static String cronRunLock(int jobId) { return "qadmin:lock:cron:running:" + jobId; }
  public static final long CRON_LOCK_MS = 90000L;
  // runLock TTL 1h（对齐 NestJS RUN_LOCK_TTL_MS=3_600_000）
  public static final long CRON_RUN_LOCK_MS = 3_600_000L;
  // 旧版 API 日志清理锁（保留兼容，新代码用 cronLock）
  public static final String LOCK_API_LOG_CLEANUP = "lock:job:apiLogCleanup";

  // ========== 性能诊断 CPU 采样总线（跨后端契约，与 NestJS DiagProfileKeys 逐字一致） ==========
  // Pub/Sub channel：采样指令广播（载荷 JSON {requestId,targets,seconds,top,raw,wid}）
  public static final String DIAG_PROFILE_CMD_CHANNEL = "qadmin:diag:profile:cmd";
  // String：JSON 采样结果，目标 worker 采完写入，发起方轮询取回后删除（TTL 120s 兜底）
  public static String diagProfileResult(String requestId, String workerId) {
    return "qadmin:diag:profile:result:" + requestId + ":" + workerId;
  }
  public static final Duration TTL_DIAG_PROFILE_RESULT = Duration.ofSeconds(120);

  // ========== Worker 注册（共享 qadmin: 前缀，与 Go/Rust 同 hash） ==========
  public static final String WORKERS = "qadmin:workers";
  public static String workerHeartbeat(String workerId) { return "qadmin:worker:" + workerId + ":heartbeat"; }
  public static String workerSnapshot(String workerId, String type) { return "qadmin:worker:" + workerId + ":snapshot:" + type; }
  // Redis 内存快照 List（监控资源采集，对齐 Go/Rust）
  public static final String SYS_MEM_SNAPSHOT = "qadmin:sys:mem_snapshot";
  public static final int MEM_SNAPSHOT_MAX = 168;  // 对齐 NestJS（每小时一次约 7 天）

  // ========== TTL ==========
  public static final Duration TTL_CAPTCHA = Duration.ofSeconds(300);
  public static final Duration TTL_LOGIN_ATTEMPTS = Duration.ofSeconds(3600);
  public static final Duration TTL_DICT_CACHE = Duration.ofSeconds(86400);
  public static final Duration TTL_CONFIG_CACHE = Duration.ofSeconds(86400);
  public static final Duration TTL_HEARTBEAT = Duration.ofSeconds(30);
  public static final Duration TTL_SNAPSHOT = Duration.ofSeconds(60);
  // API 日志清理锁 TTL 5min（与 NestJS 一致）
  public static final long LOCK_API_LOG_CLEANUP_MS = 300000L;

  // ========== 登录态缓存失效（对齐 NestJS clearUserSessionCache/clearUserSessionCacheBatch） ==========

  // 失效某用户全部登录态缓存(token/权限/角色/资料/在线态)并自增版本号，使存量 JWT 在鉴权处失效，强制重登
  // 角色/菜单/数据权限/用户角色变更后调用，防旧权限随会话 TTL 继续生效
  public static void clearUserSessionCache(RedisService redis, int userId) {
    clearAdminSessions(redis, userId);
    redis.delete(adminCacheKeys(userId));
    // 版本号存在(用户在线)才自增：使所有旧 pv 的 token 在鉴权处失效；离线用户无需处理
    if (Boolean.TRUE.equals(redis.hasKey(adminVersion(userId)))) redis.incr(adminVersion(userId));
  }

  public static void clearAdminSessions(RedisService redis, int uid) {
    redis.delete(List.of(adminToken(uid), adminTokens(uid), adminOnline(uid)));
    redis.delete(redis.scan(adminSessionToken(uid, "*"), 50));
    redis.delete(redis.scan(adminOnlineUserPattern(uid), 50));
  }

  // 批量失效（角色/菜单变更通常影响多个用户）
  public static void clearUserSessionCacheBatch(RedisService redis, List<Integer> userIds) {
    if (userIds == null) return;
    for (Integer userId : userIds) if (userId != null) clearUserSessionCache(redis, userId);
  }
}
