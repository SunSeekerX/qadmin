import Vapor

// 代理池模块 DTO + VO（对齐 NestJS proxy.dto.ts / proxy.entities.ts、Go handler dto）。
// 表 biz_proxy / biz_proxy_group / biz_proxy_group_rel / biz_proxy_config / biz_tls_fingerprint_profile。
// transport_config / config_json 为 JSON 列：读出原始字符串透传前端，写入序列化后存。

// ========== 代理 VO（biz_proxy 全列） ==========

struct ProxyVO: Content {
    var id: Int
    var tenantId: Int
    var name: String
    var url: String
    var status: Int
    var isHealthy: Int
    var lastHealthCheck: Date?
    var healthCheckFailures: Int
    var totalRequests: Int
    var successRequests: Int
    var avgLatencyMs: Int
    var baseWeight: Int
    var tier: Int
    var softConcurrencyLimit: Int
    var hardConcurrencyLimit: Int
    var lastCapacityProbe: Date?
    var transportConfig: AnyCodable?
    var expiresAt: Date?
    var fallbackMode: String
    var backupProxyId: Int?
    var expiryWarnDays: Int
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

// ========== 代理 CRUD DTO ==========

struct ReqQueryProxy: Content, Paginated {
    var pageNum: Int?
    var pageSize: Int?
    var name: String?
    var status: Int?
    var isHealthy: Int?
    var groupId: Int?
}

struct ReqCreateProxy: Content {
    var name: String
    var url: String
    var remark: String?
    var baseWeight: Int?
    var tier: Int?
    var transportConfig: AnyCodable?
    var expiresAt: String?     // 业务时区时间字符串；空串=清除到期
    var fallbackMode: String?
    var backupProxyId: Int?
    var expiryWarnDays: Int?
}

struct ReqUpdateProxy: Content {
    var name: String?
    var url: String?
    var status: Int?
    var remark: String?
    var baseWeight: Int?
    var tier: Int?
    var transportConfig: AnyCodable?
    var expiresAt: String?
    var fallbackMode: String?
    var backupProxyId: Int?
    var expiryWarnDays: Int?
}

struct ReqBatchCreateProxy: Content {
    var items: [BatchCreateProxyItem]
}

struct BatchCreateProxyItem: Content {
    var name: String
    var url: String
}

// ========== 分组 VO + DTO ==========

struct ProxyGroupVO: Content {
    var id: Int
    var tenantId: Int
    var name: String
    var description: String?
    var status: Int
    var sort: Int
    var transportConfig: AnyCodable?
    var createBy: String?
    var createTime: Date?
    var updateBy: String?
    var updateTime: Date?
    var remark: String?
}

struct ReqCreateProxyGroup: Content {
    var name: String
    var description: String?
    var status: Int?
    var sort: Int?
    var transportConfig: AnyCodable?
}

struct ReqUpdateProxyGroup: Content {
    var name: String?
    var description: String?
    var status: Int?
    var sort: Int?
    var transportConfig: AnyCodable?
}

struct ReqSetProxyGroups: Content {
    var groupIds: [Int]
}

struct ReqBatchGetProxyGroups: Content {
    var proxyIds: [Int]
}

// ========== 健康检查 / 传输配置 DTO ==========

struct ReqUpdateHealthCheckConfig: Content {
    var cronEnabled: Bool?
}

// 健康检查配置读写的返回值（单字段仍用具名 struct，Swift 不支持单元素带标签元组）
struct HealthCheckConfigValue {
    var cronEnabled: Bool
}

struct ReqBatchCheckUrls: Content {
    var urls: [String]
}

// ========== TLS 指纹配置 VO + DTO ==========

struct TlsFingerprintProfileVO: Content {
    var id: Int
    var name: String
    var description: String?
    var ciphers: String?
    var ecdhCurve: String?
    var sigalgs: String?
    var alpnProtocols: AnyCodable?
    var minVersion: String?
    var maxVersion: String?
    var isBuiltin: Int
    var status: Int
    var sort: Int
    var createTime: Date?
    var updateTime: Date?
}

struct ReqCreateTlsProfile: Content {
    var name: String
    var description: String?
    var ciphers: String?
    var ecdhCurve: String?
    var sigalgs: String?
    var alpnProtocols: [String]?
    var minVersion: String?
    var maxVersion: String?
}

struct ReqUpdateTlsProfile: Content {
    var name: String?
    var description: String?
    var ciphers: String?
    var ecdhCurve: String?
    var sigalgs: String?
    var alpnProtocols: [String]?
    var minVersion: String?
    var maxVersion: String?
    var status: Int?
    var sort: Int?
}

// TLS 指纹测试入参（对齐 NestJS TestTlsFingerprintProfileDto）
struct ReqTestTlsProfile: Content {
    var host: String
    var port: Int?
    var profileId: Int?
}

// ========== 压测入参（对齐 NestJS StressTestRequest，字段逐字一致） ==========
// 解码侧字段可选，service 内 validateAndClamp 补默认/钳制；JSON 字段名 camelCase 与前端/NestJS 对齐。

struct ReqStressTest: Content {
    var proxyId: Int
    var targetUrl: String?
    var method: String?
    var mode: String?
    var concurrency: Int?
    var totalCount: Int?
    var durationSec: Int?
    var timeoutSec: Int?
    var steps: [Int]?
    var stepSeconds: Int?
    var bandwidthUrl: String?
    var bandwidthSamples: Int?
    var errorThreshold: Double?
    var latencyThreshold: Int?
    var socksSamples: Int?
    var keepAliveSec: Int?
}
