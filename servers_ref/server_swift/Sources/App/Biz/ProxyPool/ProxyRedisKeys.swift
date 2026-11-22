import Foundation

// 代理池 Redis Schema Registry —— 跨后端共享契约，逐字对齐 NestJS proxy_redis_keys.ts / Go / Rust。
// 全 qadmin: 前缀。任何一处与他端不一致都会导致共库时路由表/健康历史互不可见。
enum ProxyPoolKeys {
    // 前缀（带尾冒号）：builder / SCAN 通配 / strip 共用单一来源
    static let groupMembersPrefix = "qadmin:proxy:group:members:"
    static let statsPrefix = "qadmin:proxy:stats:"

    // Hash: proxyId → JSON(ProxyStaticConfig)
    static let configs = "qadmin:proxy:configs"
    // Hash: groupId → JSON(ProxyGroup)
    static let groups = "qadmin:proxy:groups"
    // Set: member = proxyId
    static func groupMembers(_ gid: Int) -> String { "\(groupMembersPrefix)\(gid)" }
    // SCAN 通配符：分组成员
    static let groupMembersPattern = "qadmin:proxy:group:members:*"
    // String: 路由表版本号（管理后台每次更新 +1）
    static let routeVersion = "qadmin:proxy:route:version"
    // Hash: 运行时统计 per-context（proxyId:ctx）
    static func stats(_ proxyId: Int, _ ctx: String) -> String { "\(statsPrefix)\(proxyId):\(ctx)" }
    // List: 健康检查历史（最多 50 条，7 天 TTL）
    static func healthHistory(_ proxyId: Int) -> String { "qadmin:proxy:health_history:\(proxyId)" }
    // Pub/Sub channel: 配置变更通知广播
    static let configChangedChannel = "qadmin:proxy:config-changed"
    // String: 健康检查 leader election 锁
    static let healthCheckLock = "qadmin:proxy:health_check_lock"
    // SCAN 通配符 + probe 后缀（运行态统计扫描用）
    static let statsPattern = "qadmin:proxy:stats:*"
    static let statsProbeSuffix = ":probe"
}

// 代理池分布式锁（跨后端契约，与 NestJS/Go/Rust 逐字一致）
enum ProxyLockKeys {
    static let mysqlSync = "qadmin:proxy:mysql_sync"
    static let mainSync = "qadmin:proxy:main_sync"
    static let groupWriteLock = "qadmin:proxy:group_write_lock"
    static let seedLock = "qadmin:lock:proxy:seed"
    static let reconcileLock = "qadmin:lock:proxy:reconcile"
}

// TLS 指纹配置 key（CRUD 后 INCR 版本号 + PUBLISH 变更广播）
enum TlsFingerprintKeys {
    static let changedChannel = "qadmin:tls_fp:changed"
    static let versionKey = "qadmin:tls_fp:version"
}

// 压测任务 key（跨 worker 共享：任务元数据 Hash 任何 worker 可读，进度/停止经 Pub/Sub，活跃计数全局原子）。
// 逐字对齐 NestJS proxy_redis_keys.ts ProxyStressKeys / Go rediskey。任何不一致都会导致 SSE 跨 worker 读不到任务或停止信号失效。
enum ProxyStressKeys {
    // Hash: { status, ticket, createdAt, proxyId, mode, result?, error? } — 任务元数据，任何 worker 可读
    static func task(_ taskId: String) -> String { "qadmin:proxy:stress:task:\(taskId)" }
    static func tenantTasks(_ tenantId: Int) -> String { "qadmin:proxy:stress:tenant:\(tenantId):tasks" }
    // Pub/Sub channel: 进度快照广播，SSE 订阅用
    static func progressChannel(_ taskId: String) -> String { "qadmin:proxy:stress:progress:\(taskId)" }
    // Pub/Sub channel: 跨 worker 停止信号，运行任务的 worker 订阅
    static func stopChannel(_ taskId: String) -> String { "qadmin:proxy:stress:stop:\(taskId)" }
    // 任务 key 前缀（SCAN 列举运行中任务用）
    static let taskPrefix = "qadmin:proxy:stress:task:"
    // String: 活跃任务计数（INCR/DECR 原子操作，限制全局并发）
    static let activeCount = "qadmin:proxy:stress:active_count"
}

enum ProxyStressKeyTTL {
    static let taskSec = 10 * 60      // 10 分钟
    static let activeCountSec = 30 * 60 // 兜底 TTL，覆盖最长可能任务时长
}

enum ProxyStressKeyLimits {
    static let maxConcurrentTasks = 2
}

enum ProxyPoolKeyTTL {
    static let healthHistorySec = 7 * 24 * 60 * 60 // 7 天
    static let statsSec = 120                       // 运行态统计 2 分钟
}

enum ProxyPoolKeyLimits {
    static let healthHistoryMax = 50
}

enum ProxyLockTTL {
    static let mainSyncMs = 30_000
    static let groupWriteLockMs = 10_000
    static let syncLockMs = 30_000 // seed/reconcile
}

// Lua 脚本（compare-and-* 防误删/误续他端锁，逐字对齐 NestJS RELEASE_LOCK_LUA / RENEW_LOCK_LUA）
enum ProxyLua {
    static let releaseLock = "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('del',KEYS[1]) else return 0 end"
    static let renewLock = "if redis.call('get',KEYS[1])==ARGV[1] then return redis.call('expire',KEYS[1],ARGV[2]) else return 0 end"
}
