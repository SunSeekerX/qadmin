package proxyservice

import (
	"context"
	"fmt"

	"server_go/config"
	proxymodel "server_go/internal/biz/proxy_pool/model"
	"server_go/pkg/logger"

	"gorm.io/gorm"
)

var stressLog = logger.Named("ProxyStress")

// ========== 模式定义 ==========

type StressTestMode string

const (
	StressModeCount     StressTestMode = "count"
	StressModeDuration  StressTestMode = "duration"
	StressModeStep      StressTestMode = "step"
	StressModeBandwidth StressTestMode = "bandwidth"
	StressModeExplore   StressTestMode = "explore"
	StressModeSocksDiag StressTestMode = "socks_diag"
)

// ========== 预设目标 ==========

type PresetTarget struct {
	ID     string `json:"id"`
	Label  string `json:"label"`
	URL    string `json:"url"`
	Method string `json:"method"`
}

var PresetTargets = []PresetTarget{
	{ID: "google", Label: "Google", URL: "https://www.google.com", Method: "HEAD"},
	{ID: "cloudflare", Label: "Cloudflare", URL: "https://1.1.1.1/cdn-cgi/trace", Method: "GET"},
	{ID: "openai", Label: "OpenAI API", URL: "https://api.openai.com/v1/models", Method: "GET"},
	{ID: "anthropic", Label: "Anthropic API", URL: "https://api.anthropic.com/v1/messages", Method: "GET"},
	{ID: "gemini", Label: "Gemini API", URL: "https://generativelanguage.googleapis.com/$discovery/rest", Method: "GET"},
	{ID: "httpbin", Label: "HTTPBin", URL: "https://httpbin.org/get", Method: "GET"},
}

// ========== 请求参数 ==========

type StressTestRequest struct {
	ProxyID     int            `json:"proxyId"`
	TargetURL   string         `json:"targetUrl"`
	Method      string         `json:"method"`
	Mode        StressTestMode `json:"mode"`
	Concurrency int            `json:"concurrency"`
	TotalCount  int            `json:"totalCount"`
	DurationSec int            `json:"durationSec"`
	TimeoutSec  int            `json:"timeoutSec"`
	// 阶梯模式
	Steps       []int `json:"steps"`
	StepSeconds int   `json:"stepSeconds"`
	// 带宽模式
	BandwidthURL     string `json:"bandwidthUrl"`
	BandwidthSamples int    `json:"bandwidthSamples"`
	// 探索模式
	ErrorThreshold   float64 `json:"errorThreshold"`
	LatencyThreshold int64   `json:"latencyThreshold"`
	// SOCKS 诊断
	SocksSamples     int `json:"socksSamples"`
	KeepAliveSec     int `json:"keepAliveSec"`
}

// ========== 结果结构 ==========

type StressTestResult struct {
	ProxyID   int    `json:"proxyId"`
	ProxyName string `json:"proxyName"`
	ProxyURL  string `json:"proxyUrl"`
	TargetURL string `json:"targetUrl"`
	Mode      string `json:"mode"`

	DurationMs    int64   `json:"durationMs"`
	Concurrency   int     `json:"concurrency"`
	TotalRequests int64   `json:"totalRequests"`
	SuccessCount  int64   `json:"successCount"`
	FailCount     int64   `json:"failCount"`
	ErrorRate     float64 `json:"errorRate"`

	LatencyMin    int64   `json:"latencyMin"`
	LatencyAvg    int64   `json:"latencyAvg"`
	LatencyP50    int64   `json:"latencyP50"`
	LatencyP95    int64   `json:"latencyP95"`
	LatencyP99    int64   `json:"latencyP99"`
	LatencyMax    int64   `json:"latencyMax"`
	LatencyStdDev float64 `json:"latencyStdDev"`

	RPS float64 `json:"rps"`

	ErrorBreakdown map[string]int64 `json:"errorBreakdown"`

	Steps     []StepResult     `json:"steps,omitempty"`
	Bandwidth *BandwidthResult `json:"bandwidth,omitempty"`
	SocksDiag *SocksDiagResult `json:"socksDiag,omitempty"`

	// 探索模式
	MaxConcurrency int `json:"maxConcurrency,omitempty"`
}

type StepResult struct {
	Concurrency    int              `json:"concurrency"`
	DurationMs     int64            `json:"durationMs"`
	TotalRequests  int64            `json:"totalRequests"`
	SuccessCount   int64            `json:"successCount"`
	FailCount      int64            `json:"failCount"`
	ErrorRate      float64          `json:"errorRate"`
	LatencyAvg     int64            `json:"latencyAvg"`
	LatencyP50     int64            `json:"latencyP50"`
	LatencyP95     int64            `json:"latencyP95"`
	LatencyP99     int64            `json:"latencyP99"`
	LatencyMax     int64            `json:"latencyMax"`
	LatencyStdDev  float64          `json:"latencyStdDev"`
	RPS            float64          `json:"rps"`
	ErrorBreakdown map[string]int64 `json:"errorBreakdown"`
}

type BandwidthResult struct {
	DownloadBytes   int64   `json:"downloadBytes"`
	DownloadTimeMs  int64   `json:"downloadTimeMs"`
	SpeedBytesPerS  int64   `json:"speedBytesPerSec"`
	SpeedMbps       float64 `json:"speedMbps"`
	Samples         int     `json:"samples"`
	SpeedMinMbps    float64 `json:"speedMinMbps"`
	SpeedMaxMbps    float64 `json:"speedMaxMbps"`
	SpeedAvgMbps    float64 `json:"speedAvgMbps"`
	SpeedStdDevMbps float64 `json:"speedStdDevMbps"`
}

type SocksDiagResult struct {
	HandshakeBreakdown *HandshakeBreakdown `json:"handshakeBreakdown"`
	IPRotation         *IPRotationResult   `json:"ipRotation"`
	DNSLeak            *DNSLeakResult      `json:"dnsLeak"`
	KeepAlive          *KeepAliveResult    `json:"keepAlive"`
	ReuseTest          *ReuseTestResult    `json:"reuseTest"`
}

type HandshakeBreakdown struct {
	TCPConnectMs     int64 `json:"tcpConnectMs"`
	SocksHandshakeMs int64 `json:"socksHandshakeMs"`
	TLSHandshakeMs   int64 `json:"tlsHandshakeMs"`
	FirstByteMs      int64 `json:"firstByteMs"`
	TotalMs          int64 `json:"totalMs"`
	Samples          int   `json:"samples"`
}

type IPRotationResult struct {
	UniqueIPs []string       `json:"uniqueIps"`
	IPCount   int            `json:"ipCount"`
	IPDist    map[string]int `json:"ipDist"`
	Samples   int            `json:"samples"`
}

type DNSLeakResult struct {
	Socks5Direct  string `json:"socks5Direct"`
	Socks5hProxy  string `json:"socks5hProxy"`
	LeakDetected  bool   `json:"leakDetected"`
	Explanation   string `json:"explanation"`
}

type KeepAliveResult struct {
	DurationSec    int    `json:"durationSec"`
	Disconnected   bool   `json:"disconnected"`
	DisconnectAt   int64  `json:"disconnectAtMs"`
	RequestsSent   int    `json:"requestsSent"`
	RequestsOK     int    `json:"requestsOk"`
	Error          string `json:"error,omitempty"`
}

type ReuseTestResult struct {
	NewConnAvgMs   int64   `json:"newConnAvgMs"`
	ReuseAvgMs     int64   `json:"reuseAvgMs"`
	SpeedupPercent float64 `json:"speedupPercent"`
	Samples        int     `json:"samples"`
}

// ========== 实时进度快照 ==========

type ProgressSnapshot struct {
	Type        string      `json:"type"`
	Completed   int64       `json:"completed,omitempty"`
	Total       int64       `json:"total,omitempty"`
	RPS         float64     `json:"rps,omitempty"`
	ErrorRate   float64     `json:"errorRate,omitempty"`
	LatencyAvg  int64       `json:"latencyAvg,omitempty"`
	LatencyP95  int64       `json:"latencyP95,omitempty"`
	Concurrency int         `json:"concurrency,omitempty"`
	ElapsedMs   int64       `json:"elapsedMs,omitempty"`
	Data        interface{} `json:"data,omitempty"`
}

type ProgressCallback func(snapshot ProgressSnapshot)

// ========== 服务 ==========

type ProxyStressService struct {
	DB *gorm.DB
}

func NewProxyStressService(db *gorm.DB) *ProxyStressService {
	return &ProxyStressService{DB: db}
}

func (s *ProxyStressService) GetPresetTargets() []PresetTarget {
	return PresetTargets
}

func (s *ProxyStressService) proxyQuery(ctx context.Context, tenantID int) *gorm.DB {
	query := s.DB.WithContext(ctx)
	if config.C.App.TenantEnable { query = query.Where("tenant_id = ?", tenantID) }
	return query
}

func (s *ProxyStressService) checkProxyOwnership(ctx context.Context, tenantID, proxyID int) error {
	var proxy proxymodel.ProxyPool
	return s.proxyQuery(ctx, tenantID).Select("id").First(&proxy, proxyID).Error
}

// RunStressTest 执行压测（带进度回调 + 取消支持）
func (s *ProxyStressService) RunStressTest(ctx context.Context, tenantID int, req StressTestRequest, onProgress ProgressCallback) (*StressTestResult, error) {
	var proxy proxymodel.ProxyPool
	if err := s.proxyQuery(ctx, tenantID).First(&proxy, req.ProxyID).Error; err != nil {
		return nil, err
	}

	if err := s.validateAndClamp(&req); err != nil {
		return nil, err
	}

	stressLog.Infof("开始压测: 代理=%s mode=%s concurrency=%d target=%s", proxy.Name, req.Mode, req.Concurrency, req.TargetURL)

	var result *StressTestResult
	var err error

	switch req.Mode {
	case StressModeStep:
		result = s.runStepMode(ctx, proxy, req, onProgress)
	case StressModeDuration:
		result = s.runDurationMode(ctx, proxy, req, onProgress)
	case StressModeBandwidth:
		result = s.runBandwidthMode(ctx, proxy, req, onProgress)
	case StressModeExplore:
		result = s.runExploreMode(ctx, proxy, req, onProgress)
	case StressModeSocksDiag:
		result, err = s.runSocksDiagMode(ctx, proxy, req, onProgress)
		if err != nil {
			return nil, err
		}
	default:
		result = s.runCountMode(ctx, proxy, req, onProgress)
	}

	result.ProxyID = proxy.ID
	result.ProxyName = proxy.Name
	result.ProxyURL = maskProxyURL(proxy.URL)
	result.TargetURL = req.TargetURL
	result.Mode = string(req.Mode)

	stressLog.Infof("压测完成: 代理=%s total=%d success=%d fail=%d errorRate=%.1f%% rps=%.1f",
		proxy.Name, result.TotalRequests, result.SuccessCount, result.FailCount, result.ErrorRate, result.RPS)

	return result, nil
}

// ========== 输入校验和上限（对齐 NestJS validateAndClamp） ==========

var validModes = map[StressTestMode]bool{
	StressModeCount: true, StressModeDuration: true, StressModeStep: true,
	StressModeBandwidth: true, StressModeExplore: true, StressModeSocksDiag: true,
}
var validMethods = map[string]bool{
	"HEAD": true, "GET": true, "POST": true, "PUT": true, "DELETE": true, "OPTIONS": true,
}

func clampInt(val, min, def, max int) int {
	if val < min {
		val = def
	}
	if val > max {
		val = max
	}
	return val
}

func (s *ProxyStressService) validateAndClamp(req *StressTestRequest) error {
	if req.TargetURL == "" {
		req.TargetURL = "https://www.google.com"
	}
	if !validMethods[req.Method] {
		req.Method = "HEAD"
	}
	if req.Mode == "" || !validModes[req.Mode] {
		return fmt.Errorf("无效的压测模式: %s", req.Mode)
	}

	req.Concurrency = clampInt(req.Concurrency, 1, 10, 500)
	req.TotalCount = clampInt(req.TotalCount, 1, 100, 100000)
	req.DurationSec = clampInt(req.DurationSec, 1, 10, 300)
	req.TimeoutSec = clampInt(req.TimeoutSec, 1, 15, 60)

	if req.Mode == StressModeStep {
		if len(req.Steps) == 0 {
			req.Steps = []int{10, 50, 100, 200}
		}
		if len(req.Steps) > 10 {
			req.Steps = req.Steps[:10]
		}
		for i := range req.Steps {
			req.Steps[i] = clampInt(req.Steps[i], 1, 10, 1000)
		}
		req.StepSeconds = clampInt(req.StepSeconds, 5, 10, 60)
	}
	if req.Mode == StressModeBandwidth {
		if req.BandwidthURL == "" {
			req.BandwidthURL = "https://speed.cloudflare.com/__down?bytes=10000000"
		}
		req.BandwidthSamples = clampInt(req.BandwidthSamples, 1, 3, 20)
	}
	if req.Mode == StressModeExplore {
		req.ErrorThreshold = float64(clampInt(int(req.ErrorThreshold), 1, 15, 100))
		req.LatencyThreshold = int64(clampInt(int(req.LatencyThreshold), 100, 5000, 30000))
		req.StepSeconds = clampInt(req.StepSeconds, 5, 10, 60)
	}
	if req.Mode == StressModeSocksDiag {
		req.SocksSamples = clampInt(req.SocksSamples, 1, 5, 20)
		req.KeepAliveSec = clampInt(req.KeepAliveSec, 5, 30, 120)
	}
	return nil
}
