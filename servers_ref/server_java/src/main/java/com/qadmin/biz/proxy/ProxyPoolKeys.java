package com.qadmin.biz.proxy;

// 代理池 Redis Schema Registry（逐字对齐 NestJS proxy_redis_keys.ts / Go rediskey）
// 跨后端契约：所有 key 命名各后端必须逐字一致，改契约同步所有后端
public final class ProxyPoolKeys {

  private ProxyPoolKeys() {}

  // 三个域前缀均派生自 qadmin: 全局前缀
  private static final String PROXY_PREFIX = "qadmin:proxy:";
  private static final String TLS_PREFIX = "qadmin:tls_fp:";
  private static final String LOCK_PROXY_PREFIX = "qadmin:lock:proxy:";

  // ========== 核心 Key ==========

  // Hash: proxyId → JSON(ProxyStaticConfig)
  public static final String CONFIGS = PROXY_PREFIX + "configs";
  // Hash: groupId → JSON(ProxyGroup)
  public static final String GROUPS = PROXY_PREFIX + "groups";
  // 分组成员 key 前缀（SCAN/strip 用）
  public static final String GROUP_MEMBERS_PREFIX = PROXY_PREFIX + "group:members:";
  // Set: member = proxyId
  public static String groupMembers(int groupId) { return GROUP_MEMBERS_PREFIX + groupId; }
  // SCAN 用通配符：分组成员
  public static final String GROUP_MEMBERS_PATTERN = GROUP_MEMBERS_PREFIX + "*";
  // String: 路由表版本号（管理后台每次更新 +1）
  public static final String ROUTE_VERSION = PROXY_PREFIX + "route:version";
  // stats key 前缀
  public static final String STATS_PREFIX = PROXY_PREFIX + "stats:";
  // Hash: 运行时统计 per-context
  public static String stats(int proxyId, String ctx) { return STATS_PREFIX + proxyId + ":" + ctx; }
  // half_open 探测锁
  public static String statsProbe(int proxyId, String ctx) { return STATS_PREFIX + proxyId + ":" + ctx + ":probe"; }
  public static final String STATS_PATTERN = STATS_PREFIX + "*";
  public static final String STATS_PROBE_SUFFIX = ":probe";
  // Pub/Sub channel: 配置变更通知广播
  public static final String CONFIG_CHANGED_CHANNEL = PROXY_PREFIX + "config-changed";
  // String: 健康检查 leader election 锁
  public static final String HEALTH_CHECK_LOCK = PROXY_PREFIX + "health_check_lock";
  // List: 健康检查历史（最多 50 条，7 天 TTL）
  public static String healthHistory(int proxyId) { return PROXY_PREFIX + "health_history:" + proxyId; }

  // ========== TLS 指纹缓存（对齐 TlsFingerprintKeys） ==========

  public static final String TLS_CHANGED_CHANNEL = TLS_PREFIX + "changed";
  public static final String TLS_VERSION_KEY = TLS_PREFIX + "version";

  // ========== 压测任务（对齐 ProxyStressKeys） ==========

  public static String stressTask(String taskId) { return PROXY_PREFIX + "stress:task:" + taskId; }
  public static String stressProgressChannel(String taskId) { return PROXY_PREFIX + "stress:progress:" + taskId; }
  public static String stressStopChannel(String taskId) { return PROXY_PREFIX + "stress:stop:" + taskId; }
  public static final String STRESS_ACTIVE_COUNT = PROXY_PREFIX + "stress:active_count";

  // ========== 分布式锁（跨后端契约，与 NestJS/Go/Rust 逐字一致）==========

  public static final String MYSQL_SYNC_LOCK = PROXY_PREFIX + "mysql_sync";
  public static final String MAIN_SYNC_LOCK = PROXY_PREFIX + "main_sync";
  public static final String GROUP_WRITE_LOCK = PROXY_PREFIX + "group_write_lock";
  public static final String SEED_LOCK = LOCK_PROXY_PREFIX + "seed";
  public static final String RECONCILE_LOCK = LOCK_PROXY_PREFIX + "reconcile";

  // ========== TTL / 限制 ==========

  public static final int HEALTH_HISTORY_TTL_SEC = 7 * 24 * 60 * 60; // 7 天
  public static final int HEALTH_HISTORY_MAX = 50;
  public static final long GROUP_WRITE_LOCK_MS = 10_000L;
  public static final int MAX_CONCURRENT_STRESS_TASKS = 2;

  // ========== Lua 脚本 ==========

  // compare-and-delete: 仅当锁 owner 匹配时才 DEL
  public static final String RELEASE_LOCK_LUA =
      "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('del',KEYS[1]) else return 0 end";
}
