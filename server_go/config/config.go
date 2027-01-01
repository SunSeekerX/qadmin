package config

import (
	"fmt"
	"os"
	"strings"

	"github.com/spf13/viper"
)

type Config struct {
	App        AppConfig        `mapstructure:"app"`
	DB         DBConfig         `mapstructure:"db"`
	Redis      RedisConfig      `mapstructure:"redis"`
	ClickHouse ClickHouseConfig `mapstructure:"clickhouse"`
	Log        LogConfig        `mapstructure:"log"`
	Public     PublicConfig     `mapstructure:"public"`
	Monitor    MonitorConfig    `mapstructure:"monitor"`
}

// [人工决策-2026-06-20 17:26:57] 引入 ClickHouse（仅分析用，弱依赖），推翻 CLAUDE.md「本项目无 ClickHouse」
type ClickHouseConfig struct {
	DSN string `mapstructure:"dsn"` // e.g. "clickhouse://user:pass@host:9000/database"，留空则代理池统计降级为关闭
}

type AppConfig struct {
	APIAccessLogEnable   bool   `mapstructure:"api_access_log_enable"`
	AppRelease           string `mapstructure:"app_release"`
	Env                  string `mapstructure:"env"`
	GinDebug             bool   `mapstructure:"gin_debug"`
	Port                 int    `mapstructure:"port"`
	APIPrefix            string `mapstructure:"api_prefix"`
	IsDemoEnv            bool   `mapstructure:"is_demo_env"`
	IsOpenDoc            bool   `mapstructure:"is_open_doc"`
	MonDiagPublicEnabled bool   `mapstructure:"mon_diag_public_enabled"`
	TokenPeriod          int    `mapstructure:"token_period"`
	DisableCron          bool   `mapstructure:"disable_cron"`
	JwtSecret            string `mapstructure:"jwt_secret"`
	UploadPath           string `mapstructure:"upload_path"`
	// 业务时区：日志时间戳、业务时区时间字符串 ↔ UTC 转换均使用此值，DB 始终存 UTC
	BizTimezone string `mapstructure:"biz_timezone"`
	// 多租户总开关，默认开启；设 false 退化为单租户（全部归系统租户 0，不隔离）。对齐 NestJS TENANT_ENABLE
	TenantEnable bool `mapstructure:"tenant_enable"`
	// API 日志保留天数（固定 cron 清理用，0 关闭对应清理）。对齐 NestJS env.apiAccessLogRetentionDays(7)/apiErrorLogRetentionDays(30)
	ApiAccessLogRetentionDays int `mapstructure:"api_access_log_retention_days"`
	ApiErrorLogRetentionDays  int `mapstructure:"api_error_log_retention_days"`
	// WebSocket 推送开关（对齐 NestJS WEBSOCKET_ENABLE）
	WebsocketEnable bool `mapstructure:"websocket_enable"`
	// 后台会话空闲期与最长有效期（秒），后者未设置时沿用 token_period。
	AdminSessionIdlePeriod int `mapstructure:"admin_session_idle_period"`
	AdminSessionMaxPeriod  int `mapstructure:"admin_session_max_period"`
}

func (app AppConfig) AdminSessionLimits() (idle, maximum int64) {
	maximum = int64(app.AdminSessionMaxPeriod)
	if maximum <= 0 {
		maximum = int64(app.TokenPeriod)
	}
	if maximum <= 0 {
		maximum = 30 * 86400
	}
	maximum = max(60, maximum)
	idle = int64(app.AdminSessionIdlePeriod)
	if idle <= 0 {
		idle = 7 * 86400
	}
	return min(idle, maximum), maximum
}

type DBConfig struct {
	Host         string `mapstructure:"host"`
	Port         int    `mapstructure:"port"`
	Database     string `mapstructure:"database"`
	User         string `mapstructure:"user"`
	Password     string `mapstructure:"password"`
	MaxIdleConns int    `mapstructure:"max_idle_conns"`
	MaxOpenConns int    `mapstructure:"max_open_conns"`
	// 其它后端(NestJS+Rust)在同一 MySQL 上的连接预留，供启动自检计算跨后端总额
	// 镜像 NestJS 的 dbPoolPeerReserved：Nest 那边预留 Go/Rust，Go 这边预留 Nest/Rust
	PeerReservedConns int  `mapstructure:"peer_reserved_conns"`
	LogMode           bool `mapstructure:"log_mode"`
}

type RedisConfig struct {
	Host     string `mapstructure:"host"`
	Port     int    `mapstructure:"port"`
	DB       int    `mapstructure:"db"`
	Password string `mapstructure:"password"`
}

type LogConfig struct {
	Level        string `mapstructure:"level"`
	Mode         string `mapstructure:"mode"`
	HttpLogStyle string `mapstructure:"http_log_style"`
}

type PublicConfig struct {
	Domain          string `mapstructure:"domain"`
	DomainAcc       string `mapstructure:"domain_acc"`
	PublicAPIPrefix string `mapstructure:"public_api_prefix"`
}

type MonitorConfig struct {
	Cron string `mapstructure:"cron"`
}

var C Config
var configFileUsed string

// Load 加载配置文件
//
// 通过 APP_ENV 环境变量或 -env 命令行参数选择环境, 默认 development
// 读取 config.<env>.yaml, 搜索路径: ./config/ → 当前目录
//
//	config.development.yaml   ← 默认
//	config.production.yaml    ← APP_ENV=production ./server
func Load() {
	_ = viper.BindEnv("app.token_period", "TOKEN_PERIOD")
	_ = viper.BindEnv("app.admin_session_idle_period", "ADMIN_SESSION_IDLE_PERIOD")
	_ = viper.BindEnv("app.admin_session_max_period", "ADMIN_SESSION_MAX_PERIOD")
	viper.SetDefault("app.api_access_log_enable", true)
	_ = viper.BindEnv("app.api_access_log_enable", "API_ACCESS_LOG_ENABLE")
	_ = viper.BindEnv("app.app_release", "APP_RELEASE")
	_ = viper.BindEnv("log.level", "LOG_LEVEL")
	_ = viper.BindEnv("log.mode", "LOG_MODE")
	_ = viper.BindEnv("log.http_log_style", "HTTP_LOG_STYLE")
	env := os.Getenv("APP_ENV")
	if env == "" {
		env = "development"
	}

	viper.SetConfigName("config." + env)
	viper.SetConfigType("yaml")
	viper.AddConfigPath("./config")
	viper.AddConfigPath(".")

	// 业务时区默认 Asia/Shanghai（对齐 NestJS BIZ_TIMEZONE），yaml 可覆盖
	viper.SetDefault("app.biz_timezone", "Asia/Shanghai")
	// 多租户默认开启（对齐 NestJS TENANT_ENABLE !== 'false'）；yaml 显式设 false 才关闭
	viper.SetDefault("app.tenant_enable", true)
	// API 日志保留天数默认值（对齐 NestJS env 默认 7/30）；yaml 显式覆盖，设 0 关闭对应清理
	viper.SetDefault("app.api_access_log_retention_days", 7)
	viper.SetDefault("app.api_error_log_retention_days", 30)

	if err := viper.ReadInConfig(); err != nil {
		panic(fmt.Sprintf("failed to read config.%s.yaml: %v", env, err))
	}

	if err := viper.Unmarshal(&C); err != nil {
		panic(fmt.Sprintf("failed to unmarshal config: %v", err))
	}

	// JWT 密钥 fail-fast：对齐 NestJS env.ts（prod 缺失/占位即拒绝启动）
	// dev 允许用 config.development.yaml 里的占位值；非 dev 必须显式覆盖为随机密钥
	if strings.TrimSpace(C.App.JwtSecret) == "" {
		panic("jwt_secret 未配置：请在 config." + env + ".yaml 设置随机密钥")
	}
	if env != "development" && isPlaceholderSecret(C.App.JwtSecret) {
		panic("jwt_secret 仍为占位值，生产环境拒绝启动：请覆盖为随机密钥")
	}

	configFileUsed = viper.ConfigFileUsed()
}

func ConfigFileUsed() string { return configFileUsed }

// isPlaceholderSecret 判断 jwt_secret 是否仍是提交在仓库里的公开占位值（忽略大小写与首尾空白）
func isPlaceholderSecret(secret string) bool {
	switch strings.ToLower(strings.TrimSpace(secret)) {
	case "change_me_to_random_secret",
		"dev-only-please-change-to-random-secret",
		"qadmin-dev-shared-jwt-secret":
		return true
	}
	return false
}

func (d DBConfig) DSN() string {
	// clientFoundRows=true: UPDATE 的 RowsAffected 返回 matched rows 而非 changed rows, 对齐 NestJS mysql2 驱动默认的 CLIENT_FOUND_ROWS 语义
	// 否则"写入值与现存值相同"(如同秒重复提交相同修改)会得到 affected=0, 被存在性判断误判为 404 [人工决策-2026-06-05 16:35:27]
	// timeout=10s 仅限制连接建立(dial), 不影响查询执行时长: 防 MySQL 网络黑洞时 dial 挂到 OS 级 TCP 超时(~2min)占满连接池
	return fmt.Sprintf("%s:%s@tcp(%s:%d)/%s?charset=utf8mb4&parseTime=True&loc=UTC&clientFoundRows=true&timeout=10s",
		d.User, d.Password, d.Host, d.Port, d.Database)
}

func (p PublicConfig) GetPublicAPIPrefix() string {
	if p.PublicAPIPrefix != "" {
		return p.PublicAPIPrefix
	}
	return C.App.APIPrefix
}
