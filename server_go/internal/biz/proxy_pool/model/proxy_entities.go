package proxymodel

import (
	"time"

	"server_go/pkg/tlsfingerprint"
	"server_go/pkg/types"
)

// ========== 代理状态枚举 ==========

const (
	ProxyStatusEnabled  = 1 // 启用
	ProxyStatusDisabled = 2 // 禁用
	ProxyStatusFault    = 3 // 故障
)

// ========== 代理池实体 ==========

// ProxyPool 对应 biz_proxy
type ProxyPool struct {
	TenantID             int           `gorm:"column:tenant_id;default:0" json:"tenantId"`
	ID                   int           `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Name                 string        `gorm:"column:name;size:100" json:"name"`
	URL                  string        `gorm:"column:url;size:500" json:"url"`
	Status               int           `gorm:"column:status;type:tinyint;default:1" json:"status"`
	IsHealthy            int           `gorm:"column:is_healthy;type:tinyint;default:1" json:"isHealthy"`
	LastHealthCheck      *time.Time    `gorm:"column:last_health_check;type:datetime" json:"lastHealthCheck"`
	HealthCheckFailures  int           `gorm:"column:health_check_failures;type:int;default:0" json:"healthCheckFailures"`
	TotalRequests        types.BigIntStr `gorm:"column:total_requests;type:bigint;default:0" json:"totalRequests"`
	SuccessRequests      types.BigIntStr `gorm:"column:success_requests;type:bigint;default:0" json:"successRequests"`
	AvgLatencyMs         int           `gorm:"column:avg_latency_ms;type:int;default:0" json:"avgLatencyMs"`
	BaseWeight           int           `gorm:"column:base_weight;type:int;default:30" json:"baseWeight"`
	Tier                 int           `gorm:"column:tier;type:tinyint;default:3" json:"tier"`
	SoftConcurrencyLimit int           `gorm:"column:soft_concurrency_limit;type:int;default:0" json:"softConcurrencyLimit"`
	HardConcurrencyLimit int           `gorm:"column:hard_concurrency_limit;type:int;default:0" json:"hardConcurrencyLimit"`
	LastCapacityProbe    *time.Time    `gorm:"column:last_capacity_probe;type:datetime" json:"lastCapacityProbe"`
	TransportConfig      types.JSONMap `gorm:"column:transport_config;type:json" json:"transportConfig"`
	ExpiresAt            *time.Time    `gorm:"column:expires_at;type:datetime" json:"expiresAt"`
	FallbackMode         string        `gorm:"column:fallback_mode;size:20;default:none" json:"fallbackMode"`
	BackupProxyID        *int          `gorm:"column:backup_proxy_id" json:"backupProxyId"`
	ExpiryWarnDays       int           `gorm:"column:expiry_warn_days;type:int;default:0" json:"expiryWarnDays"`
	types.BaseEntity
}

func (ProxyPool) TableName() string { return "biz_proxy" }

// ProxyGroup 对应 biz_proxy_group
type ProxyGroup struct {
	TenantID        int           `gorm:"column:tenant_id;default:0" json:"tenantId"`
	ID              int           `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Name            string        `gorm:"column:name;size:100" json:"name"`
	Description     *string       `gorm:"column:description;size:500" json:"description"`
	Status          int           `gorm:"column:status;type:tinyint;default:1" json:"status"`
	Sort            int           `gorm:"column:sort;type:int;default:0" json:"sort"`
	TransportConfig types.JSONMap `gorm:"column:transport_config;type:json" json:"transportConfig"`
	types.BaseEntity
}

func (ProxyGroup) TableName() string { return "biz_proxy_group" }

// ProxyGroupRel 对应 biz_proxy_group_rel
type ProxyGroupRel struct {
	TenantID int `gorm:"column:tenant_id;default:0" json:"tenantId"`
	ID      int `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	ProxyID int `gorm:"column:proxy_id" json:"proxyId"`
	GroupID int `gorm:"column:group_id" json:"groupId"`
	types.BaseEntity
}

func (ProxyGroupRel) TableName() string { return "biz_proxy_group_rel" }

// ProxyConfig 对应 biz_proxy_config
type ProxyConfig struct {
	TenantID    int     `gorm:"column:tenant_id;default:0;uniqueIndex:uk_config_key,priority:1" json:"tenantId"`
	ID          int     `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	ConfigKey   string  `gorm:"column:config_key;size:50;uniqueIndex:uk_config_key,priority:2" json:"configKey"`
	ConfigValue *string `gorm:"column:config_value;size:255" json:"configValue"`
	Description *string `gorm:"column:description;size:255" json:"description"`
	ConfigJSON  types.JSONMap `gorm:"column:config_json;type:json" json:"configJson"`
	types.BaseEntity
}

func (ProxyConfig) TableName() string { return "biz_proxy_config" }

// TlsFingerprintProfile 对应 biz_tls_fingerprint_profile
type TlsFingerprintProfile struct {
	TenantID     int            `gorm:"column:tenant_id;default:0" json:"tenantId"`
	ID           int            `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Name         string         `gorm:"column:name;size:100" json:"name"`
	Description  *string        `gorm:"column:description;size:500" json:"description"`
	Ciphers      *string        `gorm:"column:ciphers;type:text" json:"ciphers"`
	EcdhCurve    *string        `gorm:"column:ecdh_curve;size:500" json:"ecdhCurve"`
	Sigalgs      *string        `gorm:"column:sigalgs;size:500" json:"sigalgs"`
	AlpnProtocols types.JSONArray `gorm:"column:alpn_protocols;type:json" json:"alpnProtocols"`
	MinVersion   *string        `gorm:"column:min_version;size:20" json:"minVersion"`
	MaxVersion   *string        `gorm:"column:max_version;size:20" json:"maxVersion"`

	// [人工决策-2026-06-26 21:38:24] Go utls 深度指纹字段（uint16 数组，精确控制 ClientHello），来源 llysc 项目
	// Go 可通过 utls 精确构造 ClientHello 实现浏览器级 TLS 指纹模拟，NestJS/Rust 不映射这些列（不用 utls）
	EnableGREASE        int              `gorm:"column:enable_grease;type:tinyint;default:0" json:"-"`
	CipherSuitesRaw     types.Uint16Slice `gorm:"column:cipher_suites_raw;type:json" json:"-"`
	CurvesRaw           types.Uint16Slice `gorm:"column:curves_raw;type:json" json:"curvesRaw"`
	PointFormats        types.Uint16Slice `gorm:"column:point_formats;type:json" json:"pointFormats"`
	SignatureAlgsRaw    types.Uint16Slice `gorm:"column:signature_algs_raw;type:json" json:"signatureAlgsRaw"`
	SupportedVersions   types.Uint16Slice `gorm:"column:supported_versions;type:json" json:"supportedVersions"`
	KeyShareGroups      types.Uint16Slice `gorm:"column:key_share_groups;type:json" json:"keyShareGroups"`
	PSKModes            types.Uint16Slice `gorm:"column:psk_modes;type:json" json:"pskModes"`
	Extensions          types.Uint16Slice `gorm:"column:extensions;type:json" json:"extensions"`

	IsBuiltin    int            `gorm:"column:is_builtin;type:tinyint;default:0" json:"isBuiltin"`
	Status       int            `gorm:"column:status;type:tinyint;default:1" json:"status"`
	Sort         int            `gorm:"column:sort;type:int;default:0" json:"sort"`
	CreateTime   *types.FlexTime `gorm:"column:create_time;type:datetime" json:"createTime"`
	UpdateTime   *types.FlexTime `gorm:"column:update_time;type:datetime" json:"updateTime"`
	CreateBy     string         `gorm:"column:create_by;size:30;default:''" json:"createBy"`
	UpdateBy     string         `gorm:"column:update_by;size:30;default:''" json:"updateBy"`
	Remark       string         `gorm:"column:remark;default:''" json:"remark"`
}

func (TlsFingerprintProfile) TableName() string { return "biz_tls_fingerprint_profile" }

// ToTLSProfile 转换为运行时 Profile（供 dialer 使用）
func (p *TlsFingerprintProfile) ToTLSProfile() *tlsfingerprint.Profile {
	return &tlsfingerprint.Profile{
		Name:                p.Name,
		EnableGREASE:        p.EnableGREASE == 1,
		CipherSuites:        p.CipherSuitesRaw,
		Curves:              p.CurvesRaw,
		PointFormats:        p.PointFormats,
		SignatureAlgorithms: p.SignatureAlgsRaw,
		ALPNProtocols:       p.parseALPNProtocols(),
		SupportedVersions:   p.SupportedVersions,
		KeyShareGroups:      p.KeyShareGroups,
		PSKModes:            p.PSKModes,
		Extensions:          p.Extensions,
	}
}

// parseALPNProtocols 从 JSONArray 提取 ALPN 协议列表
func (p *TlsFingerprintProfile) parseALPNProtocols() []string {
	if p.AlpnProtocols == nil {
		return nil
	}
	result := make([]string, 0, len(p.AlpnProtocols))
	for _, v := range p.AlpnProtocols {
		if s, ok := v.(string); ok {
			result = append(result, s)
		}
	}
	if len(result) == 0 {
		return nil
	}
	return result
}

