package proxycore

// 代理池核心 — 纯函数 + 纯数据结构，无 DI 依赖
// 对标 NestJS proxy_pool_core.ts

import (
	"encoding/json"
	"math"
	"math/rand"
	"regexp"
	"strings"
	"sync"
	"time"
)

// ========== contextKey 派生 ==========

var HostToContext = map[string]string{
	"api.openai.com":                       "openai",
	"api.anthropic.com":                    "anthropic",
	"generativelanguage.googleapis.com":    "gemini",
	"q.us-east-1.amazonaws.com":            "kiro",
	"codewhisperer.us-east-1.amazonaws.com": "kiro",
	"integrate.api.nvidia.com":             "nvidia",
	"codex.openai.com":                     "codex",
}

var contextKeyRe = regexp.MustCompile(`^[a-z0-9_]{1,30}$`)

func ValidateContextKey(key string) bool { return contextKeyRe.MatchString(key) }

func DeriveContextKey(baseURL string) string {
	// 简单解析 host
	u := baseURL
	if idx := strings.Index(u, "://"); idx >= 0 {
		u = u[idx+3:]
	}
	if idx := strings.IndexAny(u, "/?#"); idx >= 0 {
		u = u[:idx]
	}
	// 去掉端口
	if idx := strings.LastIndex(u, ":"); idx >= 0 {
		u = u[:idx]
	}
	host := strings.ToLower(u)
	if ctx, ok := HostToContext[host]; ok {
		return ctx
	}
	return "default"
}

// ========== 类型定义 ==========

// TransportConfig 传输层配置（对标 NestJS proxy_pool_core.ts TransportConfig）
type TransportConfig struct {
	TcpNoDelay                *bool `json:"tcpNoDelay,omitempty"`
	TcpKeepAlive              *bool `json:"tcpKeepAlive,omitempty"`
	TcpKeepAliveInitialDelay  *int  `json:"tcpKeepAliveInitialDelay,omitempty"`
	Connections               *int  `json:"connections,omitempty"`
	Pipelining                *int  `json:"pipelining,omitempty"`
	AllowH2                   *bool `json:"allowH2,omitempty"`
	KeepAliveTimeout          *int  `json:"keepAliveTimeout,omitempty"`
	KeepAliveMaxTimeout       *int  `json:"keepAliveMaxTimeout,omitempty"`
	HeadersTimeout            *int  `json:"headersTimeout,omitempty"`
	BodyTimeout               *int  `json:"bodyTimeout,omitempty"`
	SocksTimeout              *int  `json:"socksTimeout,omitempty"`
	MaxCachedSessions         *int  `json:"maxCachedSessions,omitempty"`
	TlsFingerprintProfileId   *int  `json:"tlsFingerprintProfileId,omitempty"`
	SocksTlsVerify            *bool `json:"socksTlsVerify,omitempty"`
}

// DefaultTransportConfig 对齐 NestJS DEFAULT_TRANSPORT_CONFIG（proxy_pool_core.ts），作为三级合并的兜底基底。
// 缺它时 Go 裸 Transport 默认每 host 仅 2 条空闲连接且不启用 h2，远低于 NestJS（240 连接 + h2），高并发转发下连接复用严重打折。
func DefaultTransportConfig() TransportConfig {
	boolTrue := true
	boolFalse := false
	tcpKeepAliveInitialDelay := 30000
	connections := 240
	pipelining := 1
	keepAliveTimeout := 90000
	keepAliveMaxTimeout := 600000
	headersTimeout := 120000
	bodyTimeout := 600000
	socksTimeout := 10000
	maxCachedSessions := 100
	return TransportConfig{
		TcpNoDelay:               &boolTrue,
		TcpKeepAlive:             &boolTrue,
		TcpKeepAliveInitialDelay: &tcpKeepAliveInitialDelay,
		Connections:              &connections,
		Pipelining:               &pipelining,
		AllowH2:                  &boolFalse, // 对齐 NestJS：默认纯 HTTP/1.1（pipelining=1 下 h2 多路复用无收益），需 h2 的代理在管理端 per-proxy 配置覆盖
		KeepAliveTimeout:         &keepAliveTimeout,
		KeepAliveMaxTimeout:      &keepAliveMaxTimeout,
		HeadersTimeout:           &headersTimeout,
		BodyTimeout:              &bodyTimeout,
		SocksTimeout:             &socksTimeout,
		MaxCachedSessions:        &maxCachedSessions,
		SocksTlsVerify:           &boolFalse,
	}
}

// ResolveTransportConfig 三级合并：default <- global <- group <- proxy，后级覆盖前级（对齐 NestJS resolveTransportConfig 的 {...DEFAULT, ...layers}）
func ResolveTransportConfig(global, group, proxy *TransportConfig) TransportConfig {
	result := DefaultTransportConfig()
	for _, layer := range []*TransportConfig{global, group, proxy} {
		if layer == nil {
			continue
		}
		if layer.TcpNoDelay != nil { result.TcpNoDelay = layer.TcpNoDelay }
		if layer.TcpKeepAlive != nil { result.TcpKeepAlive = layer.TcpKeepAlive }
		if layer.TcpKeepAliveInitialDelay != nil { result.TcpKeepAliveInitialDelay = layer.TcpKeepAliveInitialDelay }
		if layer.Connections != nil { result.Connections = layer.Connections }
		if layer.Pipelining != nil { result.Pipelining = layer.Pipelining }
		if layer.AllowH2 != nil { result.AllowH2 = layer.AllowH2 }
		if layer.KeepAliveTimeout != nil { result.KeepAliveTimeout = layer.KeepAliveTimeout }
		if layer.KeepAliveMaxTimeout != nil { result.KeepAliveMaxTimeout = layer.KeepAliveMaxTimeout }
		if layer.HeadersTimeout != nil { result.HeadersTimeout = layer.HeadersTimeout }
		if layer.BodyTimeout != nil { result.BodyTimeout = layer.BodyTimeout }
		if layer.SocksTimeout != nil { result.SocksTimeout = layer.SocksTimeout }
		if layer.MaxCachedSessions != nil { result.MaxCachedSessions = layer.MaxCachedSessions }
		if layer.TlsFingerprintProfileId != nil { result.TlsFingerprintProfileId = layer.TlsFingerprintProfileId }
		if layer.SocksTlsVerify != nil { result.SocksTlsVerify = layer.SocksTlsVerify }
	}
	return result
}

// ProxyStaticConfig 代理静态配置（不含 per-context 状态）
type ProxyStaticConfig struct {
	TenantID             int              `json:"tenantId"`
	ID                   int              `json:"id"`
	Name                 string           `json:"name"`
	URL                  string           `json:"url"`
	Status               int              `json:"status"`    // 1=启用 2=禁用 3=故障
	IsHealthy            bool             `json:"isHealthy"`
	BaseWeight           int              `json:"baseWeight"` // 0-100
	Tier                 int              `json:"tier"`       // 1=金牌 2=银牌 3=铜牌
	GroupIDs             []int            `json:"groupIds"`
	SoftConcurrencyLimit int              `json:"softConcurrencyLimit"`
	HardConcurrencyLimit int              `json:"hardConcurrencyLimit"`
	TransportConfig      *TransportConfig `json:"transportConfig,omitempty"`
}

// ReadonlyProxy 对外暴露的代理视图（含 per-context 状态）
type ReadonlyProxy struct {
	ID                   int          `json:"id"`
	URL                  string       `json:"url"`
	IsHealthy            bool         `json:"isHealthy"`
	Weight               int          `json:"weight"`
	AvgLatencyMs         int          `json:"avgLatencyMs"`
	SuccessRate          float64      `json:"successRate"`
	GroupIDs             []int        `json:"groupIds"`
	Tier                 int          `json:"tier"`
	SoftConcurrencyLimit int          `json:"softConcurrencyLimit"`
	HardConcurrencyLimit int          `json:"hardConcurrencyLimit"`
	CircuitState         CircuitState `json:"circuitState"`
}

// WeightedProxy 带权重的代理（路由表构建用）
type WeightedProxy struct {
	ID                   int          `json:"id"`
	URL                  string       `json:"url"`
	Weight               int          `json:"weight"`
	IsHealthy            bool         `json:"isHealthy"`
	GroupIDs             []int        `json:"groupIds"`
	Tier                 int          `json:"tier"`
	SoftConcurrencyLimit int          `json:"softConcurrencyLimit"`
	HardConcurrencyLimit int          `json:"hardConcurrencyLimit"`
	AvgLatencyMs         int          `json:"avgLatencyMs"`
	SuccessRate          float64      `json:"successRate"`
	CircuitState         CircuitState `json:"circuitState"`
}

// RouteEntry 路由条目（预计算，查询时直接用）
type RouteEntry struct {
	Proxies    []WeightedProxy
	AliasTable *AliasTable
}

// ========== 熔断器 ==========

type CircuitState string

const (
	CircuitClosed   CircuitState = "closed"
	CircuitOpen     CircuitState = "open"
	CircuitHalfOpen CircuitState = "half_open"
)

type CircuitBreaker struct {
	State           CircuitState `json:"state"`
	FailureCount    int          `json:"fc"`
	LastFailureTime int64        `json:"lft"` // unix ms
	OpenedAt        int64        `json:"oat"` // unix ms
	ProbeInFlight   bool         `json:"pif"`

	failureThreshold int
	failureWindowMs  int64
	cooldownMs       int64
}

func NewCircuitBreaker() *CircuitBreaker {
	return &CircuitBreaker{
		State:            CircuitClosed,
		failureThreshold: 5,
		failureWindowMs:  10_000,
		cooldownMs:       30_000,
	}
}

func (cb *CircuitBreaker) RecordSuccess() {
	if cb.State == CircuitHalfOpen {
		cb.State = CircuitClosed
		cb.ProbeInFlight = false
	}
	cb.FailureCount = 0
}

func (cb *CircuitBreaker) RecordFailure() {
	now := time.Now().UnixMilli()
	if now-cb.LastFailureTime > cb.failureWindowMs {
		cb.FailureCount = 0
	}
	cb.FailureCount++
	cb.LastFailureTime = now

	if cb.State == CircuitHalfOpen {
		cb.State = CircuitOpen
		cb.OpenedAt = now
		cb.ProbeInFlight = false
		return
	}
	if cb.State == CircuitClosed && cb.FailureCount >= cb.failureThreshold {
		cb.State = CircuitOpen
		cb.OpenedAt = now
	}
}

func (cb *CircuitBreaker) CheckHalfOpen() bool {
	if cb.State == CircuitOpen && time.Now().UnixMilli()-cb.OpenedAt >= cb.cooldownMs {
		cb.State = CircuitHalfOpen
		cb.ProbeInFlight = false
		return true
	}
	return false
}

func (cb *CircuitBreaker) TryAcquireProbe() bool {
	if cb.State != CircuitHalfOpen {
		return false
	}
	if cb.ProbeInFlight {
		return false
	}
	cb.ProbeInFlight = true
	return true
}

func (cb *CircuitBreaker) IsAvailable() bool {
	if cb.State == CircuitClosed {
		return true
	}
	if cb.State == CircuitHalfOpen {
		return !cb.ProbeInFlight
	}
	// open
	cb.CheckHalfOpen()
	return cb.State == CircuitHalfOpen && !cb.ProbeInFlight
}

type circuitBreakerJSON struct {
	State CircuitState `json:"state"`
	FC    int          `json:"fc"`
	LFT   int64       `json:"lft"`
	OAT   int64       `json:"oat"`
	PIF   bool        `json:"pif"`
}

func (cb *CircuitBreaker) Serialize() circuitBreakerJSON {
	return circuitBreakerJSON{State: cb.State, FC: cb.FailureCount, LFT: cb.LastFailureTime, OAT: cb.OpenedAt, PIF: cb.ProbeInFlight}
}

func DeserializeCircuitBreaker(data circuitBreakerJSON) *CircuitBreaker {
	cb := NewCircuitBreaker()
	cb.State = data.State
	cb.FailureCount = data.FC
	cb.LastFailureTime = data.LFT
	cb.OpenedAt = data.OAT
	cb.ProbeInFlight = data.PIF
	return cb
}

// ========== 慢启动 ==========

type SlowStart struct {
	StartTime  int64 `json:"st"`
	Active     bool  `json:"a"`
	durationMs int64
	minFactor  float64
}

func NewSlowStart() *SlowStart {
	return &SlowStart{durationMs: 60_000, minFactor: 0.1}
}

func (ss *SlowStart) Start() {
	ss.StartTime = time.Now().UnixMilli()
	ss.Active = true
}

func (ss *SlowStart) GetFactor() float64 {
	if !ss.Active {
		return 1.0
	}
	elapsed := time.Now().UnixMilli() - ss.StartTime
	if elapsed >= ss.durationMs {
		ss.Active = false
		return 1.0
	}
	return ss.minFactor + (1.0-ss.minFactor)*(float64(elapsed)/float64(ss.durationMs))
}

func (ss *SlowStart) IsActive() bool { return ss.Active }

type slowStartJSON struct {
	ST int64 `json:"st"`
	A  bool  `json:"a"`
}

func (ss *SlowStart) Serialize() slowStartJSON {
	return slowStartJSON{ST: ss.StartTime, A: ss.Active}
}

func DeserializeSlowStart(data slowStartJSON) *SlowStart {
	ss := NewSlowStart()
	ss.StartTime = data.ST
	ss.Active = data.A
	return ss
}

// ========== 滑动窗口 ==========

type windowBucket struct {
	Requests    int   `json:"r"`
	Successes   int   `json:"s"`
	TotalLatency int64 `json:"tl"`
	MaxLatency  int64 `json:"ml"`
	Timestamp   int64 `json:"ts"` // bucket 起始时间 (ms)
}

type WindowStats struct {
	Requests    int
	Successes   int
	AvgLatency  int
	P99Latency  int64 // 简化：用 bucket 级 max 近似
	SuccessRate float64
}

type SlidingWindow struct {
	buckets         []windowBucket
	bucketCount     int
	bucketDurationMs int64
	mu              sync.Mutex
}

func NewSlidingWindow(windowDurationMs int64, bucketCount int) *SlidingWindow {
	buckets := make([]windowBucket, bucketCount)
	return &SlidingWindow{
		buckets:         buckets,
		bucketCount:     bucketCount,
		bucketDurationMs: windowDurationMs / int64(bucketCount),
	}
}

func (sw *SlidingWindow) getCurrentBucket() *windowBucket {
	now := time.Now().UnixMilli()
	bucketTime := (now / sw.bucketDurationMs) * sw.bucketDurationMs
	idx := int((now / sw.bucketDurationMs) % int64(sw.bucketCount))

	if sw.buckets[idx].Timestamp != bucketTime {
		sw.buckets[idx] = windowBucket{Timestamp: bucketTime}
	}
	return &sw.buckets[idx]
}

func (sw *SlidingWindow) Record(success bool, latencyMs int64) {
	sw.mu.Lock()
	defer sw.mu.Unlock()
	b := sw.getCurrentBucket()
	b.Requests++
	if success {
		b.Successes++
	}
	b.TotalLatency += latencyMs
	if latencyMs > b.MaxLatency {
		b.MaxLatency = latencyMs
	}
}

func (sw *SlidingWindow) GetStats() WindowStats {
	sw.mu.Lock()
	defer sw.mu.Unlock()
	now := time.Now().UnixMilli()
	windowStart := now - int64(sw.bucketCount)*sw.bucketDurationMs
	var requests, successes int
	var totalLatency, maxLatency int64

	for i := range sw.buckets {
		b := &sw.buckets[i]
		if b.Timestamp >= windowStart && b.Requests > 0 {
			requests += b.Requests
			successes += b.Successes
			totalLatency += b.TotalLatency
			if b.MaxLatency > maxLatency {
				maxLatency = b.MaxLatency
			}
		}
	}

	var avgLatency int
	var successRate float64 = 1.0
	if requests > 0 {
		avgLatency = int(math.Round(float64(totalLatency) / float64(requests)))
		successRate = float64(successes) / float64(requests)
	}
	return WindowStats{
		Requests:    requests,
		Successes:   successes,
		AvgLatency:  avgLatency,
		P99Latency:  maxLatency,
		SuccessRate: successRate,
	}
}

type slidingWindowJSON struct {
	B  []windowBucket `json:"b"`
	BD int64          `json:"bd"`
}

func (sw *SlidingWindow) Serialize() slidingWindowJSON {
	sw.mu.Lock()
	defer sw.mu.Unlock()
	buckets := make([]windowBucket, len(sw.buckets))
	copy(buckets, sw.buckets)
	return slidingWindowJSON{B: buckets, BD: sw.bucketDurationMs}
}

func DeserializeSlidingWindow(data slidingWindowJSON, windowDurationMs int64) *SlidingWindow {
	bucketCount := len(data.B)
	sw := &SlidingWindow{
		buckets:         make([]windowBucket, bucketCount),
		bucketCount:     bucketCount,
		bucketDurationMs: data.BD,
	}
	copy(sw.buckets, data.B)
	return sw
}

// ========== 代理运行时状态（per proxyId:contextKey） ==========

type ProxyRuntimeState struct {
	ProxyID        int
	ContextKey     string
	Window1m       *SlidingWindow
	Window5m       *SlidingWindow
	Window15m      *SlidingWindow
	CircuitBreaker *CircuitBreaker
	SlowStart      *SlowStart
	Weight         int
	LastActive     int64
}

func NewProxyRuntimeState(proxyID int, contextKey string) *ProxyRuntimeState {
	return &ProxyRuntimeState{
		ProxyID:        proxyID,
		ContextKey:     contextKey,
		Window1m:       NewSlidingWindow(60_000, 60),
		Window5m:       NewSlidingWindow(300_000, 60),
		Window15m:      NewSlidingWindow(900_000, 60),
		CircuitBreaker: NewCircuitBreaker(),
		SlowStart:      NewSlowStart(),
	}
}

// Record 只记录已裁决的传输层结果；transportOk 由上层 RecordResult 用 IsProxyTransportOk 统一裁决
// （对齐 NestJS：state.record 不再自行按 success/statusCode 重算，避免双处口径漂移）
func (s *ProxyRuntimeState) Record(transportOk bool, latencyMs int64, errorType string) {
	s.LastActive = time.Now().UnixMilli()

	// GOAWAY 是正常 HTTP/2 连接关闭，不计入任何统计
	if !transportOk && errorType == "goaway" {
		// half_open 时释放 probe 标记，让下次请求重新探测
		if s.CircuitBreaker.State == CircuitHalfOpen {
			s.CircuitBreaker.ProbeInFlight = false
		}
		return
	}

	s.Window1m.Record(transportOk, latencyMs)
	s.Window5m.Record(transportOk, latencyMs)
	s.Window15m.Record(transportOk, latencyMs)

	if transportOk {
		s.CircuitBreaker.RecordSuccess()
	} else {
		s.CircuitBreaker.RecordFailure()
	}
}

type runtimeStateJSON struct {
	W1  slidingWindowJSON  `json:"w1"`
	W5  slidingWindowJSON  `json:"w5"`
	W15 slidingWindowJSON  `json:"w15"`
	CB  circuitBreakerJSON `json:"cb"`
	SS  slowStartJSON      `json:"ss"`
	WT  int                `json:"wt"`
	LA  int64              `json:"la"`
}

func (s *ProxyRuntimeState) Serialize() string {
	data := runtimeStateJSON{
		W1:  s.Window1m.Serialize(),
		W5:  s.Window5m.Serialize(),
		W15: s.Window15m.Serialize(),
		CB:  s.CircuitBreaker.Serialize(),
		SS:  s.SlowStart.Serialize(),
		WT:  s.Weight,
		LA:  s.LastActive,
	}
	b, err := json.Marshal(data)
	if err != nil {
		return "{}"
	}
	return string(b)
}

func DeserializeRuntimeState(proxyID int, contextKey string, jsonStr string) (*ProxyRuntimeState, error) {
	var data runtimeStateJSON
	if err := json.Unmarshal([]byte(jsonStr), &data); err != nil {
		return nil, err
	}
	return &ProxyRuntimeState{
		ProxyID:        proxyID,
		ContextKey:     contextKey,
		Window1m:       DeserializeSlidingWindow(data.W1, 60_000),
		Window5m:       DeserializeSlidingWindow(data.W5, 300_000),
		Window15m:      DeserializeSlidingWindow(data.W15, 900_000),
		CircuitBreaker: DeserializeCircuitBreaker(data.CB),
		SlowStart:      DeserializeSlowStart(data.SS),
		Weight:         data.WT,
		LastActive:     data.LA,
	}, nil
}

// ========== 跨 Worker 分片聚合 ==========

type AggregatedStats struct {
	Requests1m    int
	SuccessRate1m float64
	P99Latency1m  int64
	Requests5m    int
	SuccessRate5m float64
}

func AggregateShardStats(states []*ProxyRuntimeState) AggregatedStats {
	var requests1m, successes1m, requests5m, successes5m int
	var maxP99Latency1m int64
	for _, state := range states {
		stats1m := state.Window1m.GetStats()
		requests1m += stats1m.Requests
		successes1m += stats1m.Successes
		if stats1m.P99Latency > maxP99Latency1m {
			maxP99Latency1m = stats1m.P99Latency
		}
		stats5m := state.Window5m.GetStats()
		requests5m += stats5m.Requests
		successes5m += stats5m.Successes
	}
	successRate1m := 1.0
	if requests1m > 0 {
		successRate1m = float64(successes1m) / float64(requests1m)
	}
	successRate5m := 1.0
	if requests5m > 0 {
		successRate5m = float64(successes5m) / float64(requests5m)
	}
	return AggregatedStats{
		Requests1m:    requests1m,
		SuccessRate1m: successRate1m,
		P99Latency1m:  maxP99Latency1m,
		Requests5m:    requests5m,
		SuccessRate5m: successRate5m,
	}
}

// ========== 动态权重计算 ==========

func ComputeHealthFactor(successRate1m float64) float64 {
	if successRate1m >= 0.99 {
		return 1.0
	}
	if successRate1m >= 0.95 {
		return 0.8
	}
	if successRate1m >= 0.90 {
		return 0.7
	}
	if successRate1m >= 0.80 {
		return 0.5
	}
	if successRate1m >= 0.50 {
		return 0.3
	}
	return 0
}

func ComputeLatencyFactor(p99Ms int64) float64 {
	if p99Ms <= 0 {
		return 1.0
	}
	if p99Ms <= 200 {
		return 1.0
	}
	if p99Ms <= 500 {
		return 0.8
	}
	if p99Ms <= 1000 {
		return 0.6
	}
	if p99Ms <= 3000 {
		return 0.3
	}
	return 0.1
}

func ComputeSuccessRateFactor(rate5m float64) float64 {
	if rate5m >= 0.99 {
		return 1.0
	}
	if rate5m >= 0.95 {
		return 0.8
	}
	if rate5m >= 0.90 {
		return 0.6
	}
	if rate5m >= 0.80 {
		return 0.5
	}
	return 0.3
}

func ComputeDynamicWeight(baseWeight int, state *ProxyRuntimeState, aggregated ...AggregatedStats) int {
	// 熔断器断开 → weight = 0
	if state.CircuitBreaker.State == CircuitOpen {
		state.CircuitBreaker.CheckHalfOpen()
		if state.CircuitBreaker.State == CircuitOpen {
			return 0
		}
	}
	// 半开状态
	if state.CircuitBreaker.State == CircuitHalfOpen {
		if state.CircuitBreaker.ProbeInFlight {
			return 0
		}
		return 1
	}

	// 统计来源：有聚合数据用聚合（跨 Worker 全局视图），否则用本地窗口
	var requests1m int
	var successRate1m float64
	var p99Latency1m int64
	var requests5m int
	var successRate5m float64

	if len(aggregated) > 0 {
		agg := aggregated[0]
		requests1m = agg.Requests1m
		successRate1m = agg.SuccessRate1m
		p99Latency1m = agg.P99Latency1m
		requests5m = agg.Requests5m
		successRate5m = agg.SuccessRate5m
	} else {
		stats1m := state.Window1m.GetStats()
		stats5m := state.Window5m.GetStats()
		requests1m = stats1m.Requests
		successRate1m = stats1m.SuccessRate
		p99Latency1m = stats1m.P99Latency
		requests5m = stats5m.Requests
		successRate5m = stats5m.SuccessRate
	}

	// 无数据时返回 baseWeight
	if requests5m == 0 && requests1m == 0 {
		return int(math.Round(float64(baseWeight) * state.SlowStart.GetFactor()))
	}

	healthFactor := 1.0
	if requests1m > 0 {
		healthFactor = ComputeHealthFactor(successRate1m)
	}
	latencyFactor := 1.0
	if requests1m > 0 {
		latencyFactor = ComputeLatencyFactor(p99Latency1m)
	}
	successRateFactor := 1.0
	if requests5m > 0 {
		successRateFactor = ComputeSuccessRateFactor(successRate5m)
	}
	slowStartFactor := state.SlowStart.GetFactor()

	weight := int(math.Round(float64(baseWeight) * healthFactor * latencyFactor * successRateFactor * slowStartFactor))
	if weight < 0 {
		return 0
	}
	if weight > 100 {
		return 100
	}
	return weight
}

// ========== Alias Table (Vose's Alias Method) ==========

type AliasTable struct {
	prob  []float64
	alias []int
	items []WeightedProxy
	n     int
	mu    sync.Mutex
}

func NewAliasTable(items []WeightedProxy) *AliasTable {
	n := len(items)
	at := &AliasTable{items: items, n: n}
	if n == 0 {
		return at
	}

	totalWeight := 0.0
	for _, p := range items {
		totalWeight += float64(p.Weight)
	}

	at.prob = make([]float64, n)
	at.alias = make([]int, n)

	if totalWeight <= 0 {
		for i := range at.prob {
			at.prob[i] = 1.0
		}
		return at
	}

	// 归一化为 n * p_i
	scaled := make([]float64, n)
	for i, p := range items {
		scaled[i] = (float64(p.Weight) / totalWeight) * float64(n)
	}

	// Vose's algorithm
	small := make([]int, 0, n)
	large := make([]int, 0, n)
	for i := 0; i < n; i++ {
		if scaled[i] < 1.0 {
			small = append(small, i)
		} else {
			large = append(large, i)
		}
	}

	for len(small) > 0 && len(large) > 0 {
		s := small[len(small)-1]
		small = small[:len(small)-1]
		l := large[len(large)-1]
		large = large[:len(large)-1]

		at.prob[s] = scaled[s]
		at.alias[s] = l
		scaled[l] = scaled[l] + scaled[s] - 1.0
		if scaled[l] < 1.0 {
			small = append(small, l)
		} else {
			large = append(large, l)
		}
	}

	// 浮点误差兜底
	for len(large) > 0 {
		l := large[len(large)-1]
		large = large[:len(large)-1]
		at.prob[l] = 1.0
	}
	for len(small) > 0 {
		s := small[len(small)-1]
		small = small[:len(small)-1]
		at.prob[s] = 1.0
	}

	return at
}

// Sample O(1) 加权随机抽样
func (at *AliasTable) Sample() *WeightedProxy {
	if at.n == 0 {
		return nil
	}
	at.mu.Lock()
	i := rand.Intn(at.n)
	r := rand.Float64()
	at.mu.Unlock()
	if r < at.prob[i] {
		return &at.items[i]
	}
	return &at.items[at.alias[i]]
}

// ========== 路由表构建 ==========

func BuildRouteEntry(proxies []WeightedProxy) *RouteEntry {
	// 按权重降序排列
	sorted := make([]WeightedProxy, len(proxies))
	copy(sorted, proxies)
	for i := 0; i < len(sorted); i++ {
		for j := i + 1; j < len(sorted); j++ {
			if sorted[j].Weight > sorted[i].Weight {
				sorted[i], sorted[j] = sorted[j], sorted[i]
			}
		}
	}
	return &RouteEntry{
		Proxies:    sorted,
		AliasTable: NewAliasTable(sorted),
	}
}

func BuildReadonlyProxy(config *ProxyStaticConfig, state *ProxyRuntimeState) ReadonlyProxy {
	if state == nil {
		return ReadonlyProxy{
			ID: config.ID, URL: config.URL, IsHealthy: config.IsHealthy,
			Weight: config.BaseWeight, AvgLatencyMs: 0, SuccessRate: 1.0,
			GroupIDs: config.GroupIDs, Tier: config.Tier,
			SoftConcurrencyLimit: config.SoftConcurrencyLimit,
			HardConcurrencyLimit: config.HardConcurrencyLimit,
			CircuitState: CircuitClosed,
		}
	}
	stats5m := state.Window5m.GetStats()
	return ReadonlyProxy{
		ID: config.ID, URL: config.URL, IsHealthy: config.IsHealthy,
		Weight: state.Weight, AvgLatencyMs: stats5m.AvgLatency,
		SuccessRate: stats5m.SuccessRate,
		GroupIDs: config.GroupIDs, Tier: config.Tier,
		SoftConcurrencyLimit: config.SoftConcurrencyLimit,
		HardConcurrencyLimit: config.HardConcurrencyLimit,
		CircuitState: state.CircuitBreaker.State,
	}
}

func BuildWeightedProxy(config *ProxyStaticConfig, state *ProxyRuntimeState) WeightedProxy {
	r := BuildReadonlyProxy(config, state)
	return WeightedProxy{
		ID: r.ID, URL: r.URL, Weight: r.Weight, IsHealthy: r.IsHealthy,
		GroupIDs: r.GroupIDs, Tier: r.Tier,
		SoftConcurrencyLimit: r.SoftConcurrencyLimit,
		HardConcurrencyLimit: r.HardConcurrencyLimit,
		AvgLatencyMs: r.AvgLatencyMs, SuccessRate: r.SuccessRate,
		CircuitState: r.CircuitState,
	}
}

// ClassifyProxyErrorFromStatus 仅从 statusCode 推断（无 error 对象时）
func ClassifyProxyErrorFromStatus(statusCode int) string {
	if statusCode == 0 {
		return "connect"
	}
	if statusCode == 429 {
		return "429"
	}
	if statusCode >= 500 {
		return "5xx"
	}
	if statusCode == 408 || statusCode == 504 {
		return "timeout"
	}
	return "other"
}

// IsProxyTransportOk 代理健康只反映传输层：收到任何 HTTP 状态码即代理已把请求送达上游（业务 4xx/5xx 归业务侧），传输成功；
// 收不到任何响应（statusCode==0：connect 失败/超时/读超时/响应前 reset）才是传输失败。熔断/权重/统计统一用此判据。
func IsProxyTransportOk(success bool, statusCode int) bool {
	return success || statusCode != 0
}

// ClassifyProxyError 从 error 推断代理错误类型
func ClassifyProxyError(statusCode int, err error) string {
	if statusCode > 0 {
		if statusCode == 429 {
			return "429"
		}
		if statusCode >= 500 {
			return "5xx"
		}
		if statusCode == 408 || statusCode == 504 {
			return "timeout"
		}
		return "other"
	}
	if err == nil {
		return "connect"
	}
	msg := strings.ToLower(err.Error())
	if strings.Contains(msg, "goaway") {
		return "goaway"
	}
	if strings.Contains(msg, "timeout") || strings.Contains(msg, "deadline exceeded") {
		return "timeout"
	}
	if strings.Contains(msg, "connection refused") || strings.Contains(msg, "connection reset") || strings.Contains(msg, "no such host") {
		return "connect"
	}
	return "other"
}

// IsTransientNetError 判断是否为瞬时网络错误（可同代理重试）
func IsTransientNetError(err error) bool {
	if err == nil {
		return false
	}
	msg := strings.ToLower(err.Error())
	return strings.Contains(msg, "goaway") ||
		strings.Contains(msg, "connection reset") ||
		strings.Contains(msg, "broken pipe") ||
		strings.Contains(msg, "use of closed network connection")
}
