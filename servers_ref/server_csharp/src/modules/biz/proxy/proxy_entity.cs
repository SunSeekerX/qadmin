using System.Text.Json.Serialization;
using SqlSugar;
using QAdmin.Infrastructure.Tenant;

namespace QAdmin.Modules.Biz;

// 代理池实体。权威：NestJS proxy.entities.ts。表 biz_proxy/biz_proxy_group/biz_proxy_group_rel/
// biz_tls_fingerprint_profile/biz_proxy_config（均已在 init.sql 建好）。
// biz 表无 version 列，不继承 BaseEntity，公共审计列显式声明（对齐 isay/nav）。
// JSON 列用 SqlSugar IsJson 映射（走项目 camelCase 序列化器 SystemTextJsonSerializeService）。

// 代理状态
public static class ProxyStatus
{
    public const int Enabled = 1;
    public const int Disabled = 2;
    public const int Fault = 3;
}

// 传输层配置（per-proxy / per-group / 全局 override 三级合并）。可空字段，null 表示「不覆盖」。
public class TransportConfig
{
    public bool? TcpNoDelay { get; set; }
    public bool? TcpKeepAlive { get; set; }
    public int? TcpKeepAliveInitialDelay { get; set; }
    public int? Connections { get; set; }
    public int? Pipelining { get; set; }
    public bool? AllowH2 { get; set; }
    public int? KeepAliveTimeout { get; set; }
    public int? KeepAliveMaxTimeout { get; set; }
    public int? HeadersTimeout { get; set; }
    public int? BodyTimeout { get; set; }
    public int? SocksTimeout { get; set; }
    public int? MaxCachedSessions { get; set; }
    public int? TlsFingerprintProfileId { get; set; }
    public bool? SocksTlsVerify { get; set; }
}

// 代理池表
[SugarTable("biz_proxy")]
public sealed class BizProxy : ITenantEntity
{
    [SugarColumn(ColumnName = "tenant_id")]
    public int TenantId { get; set; }
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    [SugarColumn(ColumnName = "url")]
    public string Url { get; set; } = "";

    [SugarColumn(ColumnName = "status")]
    public int Status { get; set; } = ProxyStatus.Enabled;

    [SugarColumn(ColumnName = "is_healthy")]
    public int IsHealthy { get; set; } = 1;

    [SugarColumn(ColumnName = "last_health_check", IsNullable = true)]
    public DateTime? LastHealthCheck { get; set; }

    [SugarColumn(ColumnName = "health_check_failures")]
    public int HealthCheckFailures { get; set; }

    [SugarColumn(ColumnName = "total_requests")]
    public long TotalRequests { get; set; }

    [SugarColumn(ColumnName = "success_requests")]
    public long SuccessRequests { get; set; }

    [SugarColumn(ColumnName = "avg_latency_ms")]
    public int AvgLatencyMs { get; set; }

    [SugarColumn(ColumnName = "base_weight")]
    public int BaseWeight { get; set; } = 30;

    [SugarColumn(ColumnName = "tier")]
    public int Tier { get; set; } = 3;

    [SugarColumn(ColumnName = "soft_concurrency_limit")]
    public int SoftConcurrencyLimit { get; set; }

    [SugarColumn(ColumnName = "hard_concurrency_limit")]
    public int HardConcurrencyLimit { get; set; }

    [SugarColumn(ColumnName = "last_capacity_probe", IsNullable = true)]
    public DateTime? LastCapacityProbe { get; set; }

    [SugarColumn(ColumnName = "transport_config", IsJson = true, IsNullable = true)]
    public TransportConfig? TransportConfig { get; set; }

    [SugarColumn(ColumnName = "expires_at", IsNullable = true)]
    public DateTime? ExpiresAt { get; set; }

    [SugarColumn(ColumnName = "fallback_mode")]
    public string FallbackMode { get; set; } = "none";

    [SugarColumn(ColumnName = "backup_proxy_id", IsNullable = true)]
    public int? BackupProxyId { get; set; }

    [SugarColumn(ColumnName = "expiry_warn_days")]
    public int ExpiryWarnDays { get; set; }

    // 公共审计列
    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }

    [SugarColumn(ColumnName = "update_time")]
    public DateTime UpdateTime { get; set; }

    [SugarColumn(ColumnName = "create_by")]
    public string CreateBy { get; set; } = "";

    [SugarColumn(ColumnName = "update_by")]
    public string UpdateBy { get; set; } = "";

    [SugarColumn(ColumnName = "remark")]
    public string Remark { get; set; } = "";
}

// 代理分组
[SugarTable("biz_proxy_group")]
public sealed class BizProxyGroup : ITenantEntity
{
    [SugarColumn(ColumnName = "tenant_id")]
    public int TenantId { get; set; }
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    [SugarColumn(ColumnName = "description", IsNullable = true)]
    public string? Description { get; set; }

    [SugarColumn(ColumnName = "status")]
    public int Status { get; set; } = 1;

    [SugarColumn(ColumnName = "sort")]
    public int Sort { get; set; }

    [SugarColumn(ColumnName = "transport_config", IsJson = true, IsNullable = true)]
    public TransportConfig? TransportConfig { get; set; }

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }

    [SugarColumn(ColumnName = "update_time")]
    public DateTime UpdateTime { get; set; }

    [SugarColumn(ColumnName = "create_by")]
    public string CreateBy { get; set; } = "";

    [SugarColumn(ColumnName = "update_by")]
    public string UpdateBy { get; set; } = "";

    [SugarColumn(ColumnName = "remark")]
    public string Remark { get; set; } = "";
}

// 代理-分组关联（程序关联，无外键）
[SugarTable("biz_proxy_group_rel")]
public sealed class BizProxyGroupRel : ITenantEntity
{
    [SugarColumn(ColumnName = "tenant_id")]
    public int TenantId { get; set; }
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "proxy_id")]
    public int ProxyId { get; set; }

    [SugarColumn(ColumnName = "group_id")]
    public int GroupId { get; set; }

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }

    [SugarColumn(ColumnName = "update_time")]
    public DateTime UpdateTime { get; set; }

    [SugarColumn(ColumnName = "create_by")]
    public string CreateBy { get; set; } = "";

    [SugarColumn(ColumnName = "update_by")]
    public string UpdateBy { get; set; } = "";

    [SugarColumn(ColumnName = "remark")]
    public string Remark { get; set; } = "";
}

// TLS 指纹配置（内置 5 个已在 init.sql 种子，本端不再 seed）
[SugarTable("biz_tls_fingerprint_profile")]
public sealed class BizTlsFingerprintProfile
{
    [SugarColumn(ColumnName = "tenant_id")]
    public int TenantId { get; set; }
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    [SugarColumn(ColumnName = "description", IsNullable = true)]
    public string? Description { get; set; }

    [SugarColumn(ColumnName = "ciphers", IsNullable = true)]
    public string? Ciphers { get; set; }

    [SugarColumn(ColumnName = "ecdh_curve", IsNullable = true)]
    public string? EcdhCurve { get; set; }

    [SugarColumn(ColumnName = "sigalgs", IsNullable = true)]
    public string? Sigalgs { get; set; }

    [SugarColumn(ColumnName = "alpn_protocols", IsJson = true, IsNullable = true)]
    public List<string>? AlpnProtocols { get; set; }

    [SugarColumn(ColumnName = "min_version", IsNullable = true)]
    public string? MinVersion { get; set; }

    [SugarColumn(ColumnName = "max_version", IsNullable = true)]
    public string? MaxVersion { get; set; }

    [SugarColumn(ColumnName = "enable_grease")]
    public int EnableGrease { get; set; }

    [SugarColumn(ColumnName = "cipher_suites_raw", IsJson = true, IsNullable = true)]
    public List<int>? CipherSuitesRaw { get; set; }

    [SugarColumn(ColumnName = "curves_raw", IsJson = true, IsNullable = true)]
    public List<int>? CurvesRaw { get; set; }

    [SugarColumn(ColumnName = "point_formats", IsJson = true, IsNullable = true)]
    public List<int>? PointFormats { get; set; }

    [SugarColumn(ColumnName = "signature_algs_raw", IsJson = true, IsNullable = true)]
    public List<int>? SignatureAlgsRaw { get; set; }

    [SugarColumn(ColumnName = "supported_versions", IsJson = true, IsNullable = true)]
    public List<int>? SupportedVersions { get; set; }

    [SugarColumn(ColumnName = "key_share_groups", IsJson = true, IsNullable = true)]
    public List<int>? KeyShareGroups { get; set; }

    [SugarColumn(ColumnName = "psk_modes", IsJson = true, IsNullable = true)]
    public List<int>? PskModes { get; set; }

    [SugarColumn(ColumnName = "extensions", IsJson = true, IsNullable = true)]
    public List<int>? Extensions { get; set; }

    [SugarColumn(ColumnName = "is_builtin")]
    public int IsBuiltin { get; set; }

    [SugarColumn(ColumnName = "status")]
    public int Status { get; set; } = 1;

    [SugarColumn(ColumnName = "sort")]
    public int Sort { get; set; }

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }

    [SugarColumn(ColumnName = "update_time")]
    public DateTime UpdateTime { get; set; }

    [SugarColumn(ColumnName = "create_by")]
    public string CreateBy { get; set; } = "";

    [SugarColumn(ColumnName = "update_by")]
    public string UpdateBy { get; set; } = "";

    [SugarColumn(ColumnName = "remark")]
    public string Remark { get; set; } = "";
}

// 代理池模块配置（config_key 唯一：health_check / transport）
[SugarTable("biz_proxy_config")]
public sealed class BizProxyConfig : ITenantEntity
{
    [SugarColumn(ColumnName = "tenant_id")]
    public int TenantId { get; set; }
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "config_key")]
    public string ConfigKey { get; set; } = "";

    [SugarColumn(ColumnName = "config_value", IsNullable = true)]
    public string? ConfigValue { get; set; }

    [SugarColumn(ColumnName = "description", IsNullable = true)]
    public string? Description { get; set; }

    [SugarColumn(ColumnName = "config_json", IsJson = true, IsNullable = true)]
    public Dictionary<string, object>? ConfigJson { get; set; }

    [SugarColumn(ColumnName = "create_time")]
    public DateTime CreateTime { get; set; }

    [SugarColumn(ColumnName = "update_time")]
    public DateTime UpdateTime { get; set; }

    [SugarColumn(ColumnName = "create_by")]
    public string CreateBy { get; set; } = "";

    [SugarColumn(ColumnName = "update_by")]
    public string UpdateBy { get; set; } = "";

    [SugarColumn(ColumnName = "remark")]
    public string Remark { get; set; } = "";
}

// ProxyStaticConfig — 写入 qadmin:proxy:configs Hash 的 JSON 值（跨后端契约，字段名逐字对齐 NestJS buildStaticConfig）
// 注意 isHealthy 是 bool（DB tinyint 0/1 转），transportConfig/expiresAtMs/backupProxyId 为空时省略（JsonIgnore WhenWritingNull）。
public sealed class ProxyStaticConfig
{
    public int TenantId { get; set; }
    public int Id { get; set; }
    public string Name { get; set; } = "";
    public string Url { get; set; } = "";
    public int Status { get; set; }
    public bool IsHealthy { get; set; }
    public int BaseWeight { get; set; }
    public int Tier { get; set; }
    public List<int> GroupIds { get; set; } = new();
    public int SoftConcurrencyLimit { get; set; }
    public int HardConcurrencyLimit { get; set; }

    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public TransportConfig? TransportConfig { get; set; }

    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public long? ExpiresAtMs { get; set; }

    public string FallbackMode { get; set; } = "none";

    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public int? BackupProxyId { get; set; }

    public int ExpiryWarnDays { get; set; }
}

// 写入 qadmin:proxy:groups Hash 的 JSON 值
public sealed class ProxyGroupCache
{
    public int TenantId { get; set; }
    public int Id { get; set; }
    public string Name { get; set; } = "";
    public int Status { get; set; }

    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public TransportConfig? TransportConfig { get; set; }
}
