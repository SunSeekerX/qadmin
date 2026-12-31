import Vapor

// 缓存监控展示分类（对齐 NestJS mon_cache.constant.ts cacheList）。
// cacheName 为 key 前缀段，getKeys/clearCacheName 按 `${cacheName}:*` 扫描。
// 覆盖 qadmin:captcha/admin/sys 全部可监控类别（逐字对齐）。
// 故意排除「运行态协同 key」——它们是运行态权威数据不是缓存，清理会破坏系统：
//   qadmin:workers / qadmin:worker:*       worker 注册表，清了 monitor 在线聚合错乱
//   qadmin:lock:cron:* / qadmin:lock:job:* 分布式锁，清了破坏多后端调度互斥
//   qadmin:admin:repeat:*                  防重复提交，短 TTL 自愈，无监控价值
enum MonCacheConstant {
    struct CacheCategory: Content {
        var cacheName: String
        var remark: String
    }

    static let cacheList: [CacheCategory] = [
        .init(cacheName: RedisKeys.captchaPrefix, remark: "验证码"),
        .init(cacheName: RedisKeys.adminTokenPrefix, remark: "用户Token"),
        .init(cacheName: RedisKeys.adminTokensPrefix, remark: "用户多会话Token"),
        .init(cacheName: RedisKeys.adminSessionTokenPrefix, remark: "用户独立会话Token"),
        .init(cacheName: RedisKeys.adminVersionPrefix, remark: "Token版本号"),
        .init(cacheName: RedisKeys.adminNamePrefix, remark: "用户名缓存"),
        .init(cacheName: RedisKeys.adminNickNamePrefix, remark: "昵称缓存"),
        .init(cacheName: RedisKeys.adminDeptIdPrefix, remark: "部门ID缓存"),
        .init(cacheName: RedisKeys.adminDeptNamePrefix, remark: "部门名缓存"),
        .init(cacheName: RedisKeys.adminPermissionsPrefix, remark: "用户权限"),
        .init(cacheName: RedisKeys.adminRoleKeysPrefix, remark: "角色标识"),
        .init(cacheName: RedisKeys.adminRolesPrefix, remark: "用户角色"),
        .init(cacheName: RedisKeys.adminOnlinePrefixName, remark: "在线用户"),
        .init(cacheName: RedisKeys.adminLoginAttemptsPrefix, remark: "登录失败计数"),
        .init(cacheName: RedisKeys.sysConfigPrefix, remark: "系统配置缓存"),
        .init(cacheName: RedisKeys.sysDictPrefix, remark: "系统字典缓存"),
    ]

    // cacheName 必须是白名单类别
    static func isCacheName(_ name: String) -> Bool {
        cacheList.contains { $0.cacheName == name }
    }

    // cacheKey 必须落在某白名单前缀下（防绕过 UI 直读/删运行态 key）
    static func isCacheKey(_ key: String) -> Bool {
        cacheList.contains { key.hasPrefix($0.cacheName + ":") }
    }
}
