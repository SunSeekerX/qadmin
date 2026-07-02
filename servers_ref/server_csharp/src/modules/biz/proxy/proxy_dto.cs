using System.ComponentModel.DataAnnotations;

namespace QAdmin.Modules.Biz;

// 代理池 DTO。权威：NestJS proxy.dto.ts。校验从轻（对齐 csharp biz 模块风格），业务约束在 service。
// 时间字段（expiresAt）为业务时区字符串 YYYY-MM-DD HH:mm:ss，service 转 UTC；空串=清除，null=不变。

// 创建代理
public sealed class ReqCreateProxy
{
    // 对齐 NestJS CreateProxyDto @IsString：name/url 必填
    [Required] public string Name { get; set; } = "";
    [Required] public string Url { get; set; } = "";
    public string? Remark { get; set; }
    public int? BaseWeight { get; set; }
    public int? Tier { get; set; }
    public TransportConfig? TransportConfig { get; set; }
    public string? ExpiresAt { get; set; }
    public string? FallbackMode { get; set; }
    public int? BackupProxyId { get; set; }
    public int? ExpiryWarnDays { get; set; }
}

// 更新代理（仅合并非空字段）
public sealed class ReqUpdateProxy
{
    public string? Name { get; set; }
    public string? Url { get; set; }
    public int? Status { get; set; }
    public string? Remark { get; set; }
    public int? BaseWeight { get; set; }
    public int? Tier { get; set; }
    public TransportConfig? TransportConfig { get; set; }
    public string? ExpiresAt { get; set; }
    public string? FallbackMode { get; set; }
    public int? BackupProxyId { get; set; }
    public int? ExpiryWarnDays { get; set; }
}

// 查询代理（分页 + 过滤）。注意 NestJS findAll 忽略 groupId（保留字段对齐前端）。
public sealed class ReqQueryProxy
{
    public string? Name { get; set; }
    public int? Status { get; set; }
    public int? IsHealthy { get; set; }
    public int? GroupId { get; set; }
    public int? PageNum { get; set; }
    public int? PageSize { get; set; }
}

// 批量创建条目
public sealed class ReqCreateProxyItem
{
    public string Name { get; set; } = "";
    public string Url { get; set; } = "";
}

public sealed class ReqCreateProxyBatch
{
    public List<ReqCreateProxyItem> Items { get; set; } = new();
}

// 创建分组
public sealed class ReqCreateProxyGroup
{
    [Required] public string Name { get; set; } = "";
    public string? Description { get; set; }
    public int? Status { get; set; }
    public int? Sort { get; set; }
    public TransportConfig? TransportConfig { get; set; }
}

// 更新分组
public sealed class ReqUpdateProxyGroup
{
    public string? Name { get; set; }
    public string? Description { get; set; }
    public int? Status { get; set; }
    public int? Sort { get; set; }
    public TransportConfig? TransportConfig { get; set; }
}

// 批量获取代理分组
public sealed class ReqProxiesGroups
{
    public List<int> ProxyIds { get; set; } = new();
}

// 设置代理分组
public sealed class ReqSetProxyGroups
{
    public List<int> GroupIds { get; set; } = new();
}

// 更新健康检查配置
public sealed class ReqUpdateHealthCheckConfig
{
    public bool? CronEnabled { get; set; }
}

// 更新传输层配置（全局默认），全字段可空
public sealed class ReqUpdateTransportConfig : TransportConfig { }

// 批量检查 URL
public sealed class ReqBatchCheck
{
    public List<string> Urls { get; set; } = new();
}

// 创建 TLS 指纹配置
public class ReqCreateTlsProfile
{
    [Required] public string Name { get; set; } = "";
    public string? Description { get; set; }
    public string? Ciphers { get; set; }
    public string? EcdhCurve { get; set; }
    public string? Sigalgs { get; set; }
    public List<string>? AlpnProtocols { get; set; }
    public string? MinVersion { get; set; }
    public string? MaxVersion { get; set; }
}

// 更新 TLS 指纹配置
public sealed class ReqUpdateTlsProfile : ReqCreateTlsProfile
{
    public int? Status { get; set; }
    public int? Sort { get; set; }
}

// 测试 TLS 指纹配置
public sealed class ReqTestTlsProfile
{
    // 对齐 NestJS TestTlsFingerprintProfileDto @IsString host：必填
    [Required] public string Host { get; set; } = "";
    public int? Port { get; set; }
    public int? ProfileId { get; set; }
}

// 压测请求（字段 + 默认/夹取见 service ValidateAndClamp）
public sealed class StressTestRequest
{
    public int ProxyId { get; set; }
    public string? TargetUrl { get; set; }
    public string? Method { get; set; }
    public string Mode { get; set; } = "";
    public int? Concurrency { get; set; }
    public int? TotalCount { get; set; }
    public int? DurationSec { get; set; }
    public int? TimeoutSec { get; set; }
    public List<int>? Steps { get; set; }
    public int? StepSeconds { get; set; }
    public string? BandwidthUrl { get; set; }
    public int? BandwidthSamples { get; set; }
    public int? ErrorThreshold { get; set; }
    public int? LatencyThreshold { get; set; }
    public int? SocksSamples { get; set; }
    public int? KeepAliveSec { get; set; }
}

// ClickHouse 统计查询
public sealed class ProxyStatsDashboardQuery
{
    public string? TimeRange { get; set; }
}

public sealed class ProxyStatsQuery
{
    public string? TimeRange { get; set; }
    public string? ContextKey { get; set; }
}

public sealed class ProxySwitchLogQuery
{
    public int? ProxyId { get; set; }
    public string? SwitchSource { get; set; }
    public string? ContextKey { get; set; }
    public int? PageNum { get; set; }
    public int? PageSize { get; set; }
}
