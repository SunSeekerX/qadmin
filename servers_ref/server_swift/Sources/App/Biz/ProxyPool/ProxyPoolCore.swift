import Foundation

// 代理池核心 —— 纯数据结构 + 纯函数，无 DB/Redis 依赖。
// TransportConfig / ProxyStaticConfig / ProxyGroupCache 的 JSON 形状是跨后端契约（写入 Redis configs/groups Hash），
// 逐字对齐 NestJS proxy_pool_types.ts / proxy_pool_core.ts、Go core、Rust。
// 注：运行态引擎（滑动窗口/熔断器/Alias 加权随机/动态权重）是「转发热路径」专用，swift 管理后台不承载转发，故未移植（见 knownGaps）。

// 传输层配置（三级 override：global ← group ← proxy）。可空字段缺省即跳过。
struct TransportConfig: Codable {
    var tcpNoDelay: Bool?
    var tcpKeepAlive: Bool?
    var tcpKeepAliveInitialDelay: Int?
    var connections: Int?
    var pipelining: Int?
    var allowH2: Bool?
    var keepAliveTimeout: Int?
    var keepAliveMaxTimeout: Int?
    var headersTimeout: Int?
    var bodyTimeout: Int?
    var socksTimeout: Int?
    var maxCachedSessions: Int?
    var tlsFingerprintProfileId: Int?
    var socksTlsVerify: Bool?
}

// 代理静态配置（不含 per-context 运行态）。Redis configs Hash 的 value JSON 形状。
struct ProxyStaticConfig: Codable {
    var id: Int
    var tenantId: Int
    var name: String
    var url: String
    var status: Int          // 1=启用 2=禁用 3=故障
    var isHealthy: Bool
    var baseWeight: Int       // 0-100
    var tier: Int             // 1=金牌 2=银牌 3=铜牌
    var groupIds: [Int]
    var softConcurrencyLimit: Int
    var hardConcurrencyLimit: Int
    var transportConfig: TransportConfig?
    // 到期回退
    var expiresAtMs: Int?     // 到期时间(epoch ms)，空=永不过期
    var fallbackMode: String  // none/direct/proxy
    var backupProxyId: Int?
    var expiryWarnDays: Int
}

// 分组缓存（Redis groups Hash 的 value JSON 形状，对齐 NestJS groupConfigs 缓存）
struct ProxyGroupCache: Codable {
    var id: Int
    var tenantId: Int
    var name: String
    var status: Int
    var transportConfig: TransportConfig?
}

// 代理状态枚举（对齐 NestJS ProxyStatus）
enum ProxyStatus {
    static let enabled = 1
    static let disabled = 2
    static let fault = 3
}

enum ProxyPoolCore {
    // 清洗 transportConfig：去掉 nil 字段；全空返回 nil（不存数据库/Redis）。
    // Swift Codable encode(.iso8601) 不输出 nil 字段（Optional 编码即跳过），此处仅判定「是否全空」。
    static func isTransportConfigEmpty(_ tc: TransportConfig?) -> Bool {
        guard let tc else { return true }
        return tc.tcpNoDelay == nil && tc.tcpKeepAlive == nil && tc.tcpKeepAliveInitialDelay == nil
            && tc.connections == nil && tc.pipelining == nil && tc.allowH2 == nil
            && tc.keepAliveTimeout == nil && tc.keepAliveMaxTimeout == nil && tc.headersTimeout == nil
            && tc.bodyTimeout == nil && tc.socksTimeout == nil && tc.maxCachedSessions == nil
            && tc.tlsFingerprintProfileId == nil && tc.socksTlsVerify == nil
    }

    // 批量创建 URL 校验（与 NestJS urlPattern / Go 逐字一致；socks4 已移除，仅 socks5 家族）
    // [人工决策-2026-06-08 03:13:58]
    static func isValidProxyUrl(_ url: String) -> Bool {
        let pattern = "^(https?|socks5\\+tls|socks5h|socks5)://([^:@]+:[^:@]+@)?[^:/?#]+:[0-9]+$"
        return url.range(of: pattern, options: [.regularExpression, .caseInsensitive]) != nil
    }

    // 脱敏代理 URL（去除凭据，健康历史记录用，对齐 NestJS maskProxyUrl）
    static func maskProxyUrl(_ url: String) -> String {
        guard var comps = URLComponents(string: url) else { return url }
        if comps.user != nil { comps.user = "***" }
        if comps.password != nil { comps.password = "***" }
        return comps.string ?? url
    }
}
