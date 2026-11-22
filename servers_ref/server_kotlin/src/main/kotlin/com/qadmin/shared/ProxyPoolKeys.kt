package com.qadmin.shared

import java.time.Duration

// 代理池 Redis Schema Registry —— 逐字镜像 NestJS server/src/modules_biz/proxy_pool/proxy_redis_keys.ts
// 全部 qadmin:proxy:* 前缀，与 NestJS/Go/Rust 共享同一套 key（数据面消费者跨端读写）。
// 禁止在 service 中硬编码 key 字符串，新增 key 必须在此注册。
object ProxyPoolKeys {

    // 前缀（builder / SCAN 通配 / strip 共用单一来源，均以冒号结尾）
    private const val GROUP_MEMBERS_PREFIX = "qadmin:proxy:group:members:"
    private const val STATS_PREFIX = "qadmin:proxy:stats:"

    // ========== 代理池核心 Key ==========

    // Hash: proxyId → JSON(ProxyStaticConfig)
    const val CONFIGS = "qadmin:proxy:configs"
    // Hash: groupId → JSON(ProxyGroup)
    const val GROUPS = "qadmin:proxy:groups"
    // 前缀：分组成员 key（SCAN/strip 用）
    const val GROUP_MEMBERS_PREFIX_VAL = GROUP_MEMBERS_PREFIX
    // Set: member = proxyId
    fun groupMembers(gid: Int) = "$GROUP_MEMBERS_PREFIX$gid"
    // SCAN 用通配符：分组成员
    const val GROUP_MEMBERS_PATTERN = GROUP_MEMBERS_PREFIX + "*"
    // String: 路由表版本号（管理后台每次更新 +1）
    const val ROUTE_VERSION = "qadmin:proxy:route:version"
    // 前缀：运行时统计 key（SCAN/strip 用）
    const val STATS_PREFIX_VAL = STATS_PREFIX
    // Hash: 运行时统计 per-context（数据面写）
    fun stats(proxyId: Int, ctx: String) = "$STATS_PREFIX$proxyId:$ctx"
    fun statsKeys(proxyId: Int) = "qadmin:proxy:stats_keys:$proxyId"
    const val STATS_TTL_SECONDS = 120
    val WRITE_STATS_LUA = """
        if ARGV[2] ~= '' then
          local kind = redis.call('TYPE', KEYS[1]).ok
          if kind ~= 'none' and kind ~= 'hash' then redis.call('DEL', KEYS[1]) end
          redis.call('HSET', KEYS[1], ARGV[1], ARGV[2])
        end
        if redis.call('EXISTS', KEYS[1]) == 0 then return 0 end
        redis.call('EXPIRE', KEYS[1], ARGV[3])
        local clock = redis.call('TIME')
        local now = tonumber(clock[1]) * 1000 + math.floor(tonumber(clock[2]) / 1000)
        redis.call('ZADD', KEYS[2], now, KEYS[1])
        redis.call('ZREMRANGEBYSCORE', KEYS[2], '-inf', now - tonumber(ARGV[3]) * 1000)
        redis.call('EXPIRE', KEYS[2], ARGV[3])
        return 1
    """.trimIndent()
    // List: 健康检查历史（最多 50 条，7 天 TTL）
    fun healthHistory(proxyId: Int) = "qadmin:proxy:health_history:$proxyId"
    // Pub/Sub channel: 配置变更通知广播
    const val CONFIG_CHANGED_CHANNEL = "qadmin:proxy:config-changed"
    // String: 健康检查 leader election 锁
    const val HEALTH_CHECK_LOCK = "qadmin:proxy:health_check_lock"
    // SCAN 用通配符
    const val STATS_PATTERN = STATS_PREFIX + "*"
    // 用于 SCAN 时过滤 probe key
    const val STATS_PROBE_SUFFIX = ":probe"

    val HEALTH_HISTORY_TTL: Duration = Duration.ofDays(7)
    const val HEALTH_HISTORY_MAX = 50L

    // ========== TLS 指纹配置 ==========
    const val TLS_FP_CHANGED_CHANNEL = "qadmin:tls_fp:changed"
    const val TLS_FP_VERSION = "qadmin:tls_fp:version"

    // ========== 压测任务 ==========
    // Hash: { status, ticket, createdAt, proxyId, mode, result?, error? }
    fun stressTask(taskId: String) = "qadmin:proxy:stress:task:$taskId"
    fun stressTenantTasks(tenantId: Int) = "qadmin:proxy:stress:tenant:$tenantId:tasks"
    const val STRESS_TASK_PREFIX = "qadmin:proxy:stress:task:"
    // Pub/Sub channel: 进度快照广播，SSE 订阅用
    fun stressProgressChannel(taskId: String) = "qadmin:proxy:stress:progress:$taskId"
    // Pub/Sub channel: 跨 worker 停止信号
    fun stressStopChannel(taskId: String) = "qadmin:proxy:stress:stop:$taskId"
    const val STRESS_STOP_PATTERN = "qadmin:proxy:stress:stop:*"
    // String: 活跃任务计数（INCR/DECR 原子操作，限制全局并发）
    const val STRESS_ACTIVE_COUNT = "qadmin:proxy:stress:active_count"
    val STRESS_TASK_TTL: Duration = Duration.ofMinutes(10)
    const val STRESS_MAX_CONCURRENT_TASKS = 2L

    // ========== 代理池分布式锁（跨后端契约，与 NestJS/Go/Rust 逐字一致）==========
    const val LOCK_MYSQL_SYNC = "qadmin:proxy:mysql_sync"
    const val LOCK_MAIN_SYNC = "qadmin:proxy:main_sync"
    const val LOCK_GROUP_WRITE = "qadmin:proxy:group_write_lock"
    const val LOCK_SEED = "qadmin:lock:proxy:seed"
    const val LOCK_RECONCILE = "qadmin:lock:proxy:reconcile"

    val GROUP_WRITE_LOCK_TTL: Duration = Duration.ofSeconds(10)
    val SYNC_LOCK_TTL: Duration = Duration.ofSeconds(30)
}
