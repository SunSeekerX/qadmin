package proxyservice

import (
	"context"
	"crypto/tls"
	"encoding/json"
	"fmt"
	"io"
	"net"
	"net/http"
	"net/url"
	"strings"
	"sync"
	"time"

	socksProxy "golang.org/x/net/proxy"
	"gorm.io/gorm"

	"server_go/internal/base/tenant"
	proxycore "server_go/internal/biz/proxy_pool/core"
	proxymodel "server_go/internal/biz/proxy_pool/model"
	"server_go/internal/biz/proxy_pool/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/tlsfingerprint"
)

var healthLog = logger.Named("ProxyHealth")

// Redis 健康检查历史配置
const healthHistoryMax = 50

// HealthCheckResult 健康检查结果
type HealthCheckResult struct {
	Healthy    bool                   `json:"healthy"`
	LatencyMs  int64                  `json:"latencyMs"`
	StatusCode int                    `json:"statusCode,omitempty"`
	Error      string                 `json:"error,omitempty"`
	Request    map[string]interface{} `json:"request,omitempty"`
}

// HealthHistoryEntry 健康检查历史条目
type HealthHistoryEntry struct {
	Time       string                 `json:"time"`
	Healthy    bool                   `json:"healthy"`
	LatencyMs  int64                  `json:"latencyMs"`
	StatusCode int                    `json:"statusCode,omitempty"`
	Error      string                 `json:"error,omitempty"`
	Request    map[string]interface{} `json:"request,omitempty"`
}

// QualityCheckResult 质量检测结果
type QualityCheckResult struct {
	ProxyID     int                `json:"proxyId"`
	Score       int                `json:"score"`
	Grade       string             `json:"grade"`
	Summary     string             `json:"summary"`
	ExitIP      string             `json:"exitIp"`
	ExitRegion  string             `json:"exitRegion"`
	BaseLatency int64              `json:"baseLatencyMs"`
	CheckedAt   int64              `json:"checkedAt"`
	Items       []QualityCheckItem `json:"items"`
}

// QualityCheckItem 质量检测单项
type QualityCheckItem struct {
	Target     string `json:"target"`
	Status     string `json:"status"` // pass / warn / fail
	HTTPStatus int    `json:"httpStatus,omitempty"`
	LatencyMs  int64  `json:"latencyMs"`
	Message    string `json:"message"`
}

// ProxyHealthService 代理健康检查服务
type ProxyHealthService struct {
	DB          *gorm.DB
	PoolService *ProxyPoolService
	runtimeSvc  *ProxyRuntimeService

	healthCheckURL     string
	healthCheckTimeout time.Duration
	concurrency        int
	healthConfig       HealthCheckConfig
}

func NewProxyHealthService(db *gorm.DB, poolSvc *ProxyPoolService) *ProxyHealthService {
	return &ProxyHealthService{
		DB:                 db,
		PoolService:        poolSvc,
		healthCheckURL:     "https://www.google.com",
		healthCheckTimeout: 10 * time.Second,
		concurrency:        10,
		healthConfig:       HealthCheckConfig{CronEnabled: true},
	}
}

func (s *ProxyHealthService) ForTenant(tenantID *int) *ProxyHealthService {
	return &ProxyHealthService{
		DB: s.DB, PoolService: s.PoolService.ForTenant(tenantID), runtimeSvc: s.runtimeSvc,
		healthCheckURL: s.healthCheckURL, healthCheckTimeout: s.healthCheckTimeout,
		concurrency: s.concurrency,
	}
}

// SetRuntimeService 注入运行态服务
func (s *ProxyHealthService) SetRuntimeService(rs *ProxyRuntimeService) {
	s.runtimeSvc = rs
}

// GetConfig 获取配置（代理到 pool service）
func (s *ProxyHealthService) GetConfig() *HealthCheckConfig {
	cfg := s.healthConfig
	return &cfg
}

func (s *ProxyHealthService) ReloadConfig() error {
	cfg, err := s.PoolService.GetHealthCheckConfig()
	if err != nil {
		return err
	}
	if cfg == nil {
		s.healthConfig = HealthCheckConfig{CronEnabled: true}
		return nil
	}
	s.healthConfig = *cfg
	return nil
}

// ========== 健康检查 ==========

// CheckProxyByID 检查单个代理健康
func (s *ProxyHealthService) CheckProxyByID(proxyID int) (*HealthCheckResult, error) {
	var p proxymodel.ProxyPool
	if err := s.PoolService.Query().First(&p, proxyID).Error; err != nil {
		return nil, err
	}

	result := s.checkProxy(p.URL, p.Name)
	s.recordHealthCheck(proxyID, result)

	// 运行态服务处理健康状态；若代理不在运行态（如禁用代理），回退到直接更新 DB
	handled := false
	if s.runtimeSvc != nil {
		handled = s.runtimeSvc.OnHealthChanged(proxyID, result.Healthy)
	}
	if !handled {
		s.updateProxyHealth(proxyID, result)
	}
	return result, nil
}

// TryManualCheckAll 手动触发全量健康检查，Redis 锁防重复（对齐 NestJS tryManualCheckAll: 同步等待完成后返回）
func (s *ProxyHealthService) TryManualCheckAll() (bool, error) {
	return s.tryLockedCheckAll("manual")
}

// tryLockedCheckAll 带 Redis 分布式锁的全量健康检查（手动和定时入口共用）
func (s *ProxyHealthService) tryLockedCheckAll(source string) (bool, error) {
	ctx := context.Background()
	lockKey := rediskey.HealthCheckLock()
	lockToken := fmt.Sprintf("%s:%d", source, time.Now().UnixNano())

	var proxyCount int64
	if err := s.PoolService.Query().Model(&proxymodel.ProxyPool{}).Where("status = ?", proxymodel.ProxyStatusEnabled).Count(&proxyCount).Error; err != nil {
		return false, err
	}
	batches := (proxyCount + int64(s.concurrency) - 1) / int64(s.concurrency)
	ttl := time.Duration(batches)*s.healthCheckTimeout + 10*time.Second
	if ttl < 30*time.Second {
		ttl = 30 * time.Second
	}

	ok, err := rds.Client.SetNX(ctx, lockKey, lockToken, ttl).Result()
	if err != nil {
		return false, err
	}
	if !ok {
		return false, nil
	}
	defer rds.Client.Eval(ctx, rediskey.ReleaseLockLua, []string{lockKey}, lockToken)

	if err := s.checkAllProxiesInternal(source == "cron"); err != nil {
		return true, err
	}
	return true, nil
}

// CheckAllProxies 检查所有启用的代理（内部调用，不带锁）
func (s *ProxyHealthService) CheckAllProxies() error {
	return s.checkAllProxiesInternal(false)
}

func (s *ProxyHealthService) checkAllProxiesInternal(cronOnly bool) error {
	var proxies []proxymodel.ProxyPool
	if err := s.PoolService.Query().Where("status = ?", proxymodel.ProxyStatusEnabled).Find(&proxies).Error; err != nil {
		return err
	}
	if cronOnly {
		var configs []proxymodel.ProxyConfig
		if err := s.DB.Where("config_key = ?", healthConfigKey).Find(&configs).Error; err != nil {
			return err
		}
		disabled := make(map[int]bool)
		for _, cfg := range configs {
			if enabled, ok := cfg.ConfigJSON["cronEnabled"].(bool); ok && !enabled {
				disabled[cfg.TenantID] = true
			}
		}
		filtered := proxies[:0]
		for _, proxy := range proxies {
			owner := proxy.TenantID
			if !tenant.IsEnabled() {
				owner = 0
			}
			if !disabled[owner] {
				filtered = append(filtered, proxy)
			}
		}
		proxies = filtered
	}
	if len(proxies) == 0 {
		return nil
	}

	healthLog.Infof("开始健康检查，共 %d 个代理", len(proxies))

	var healthy, unhealthy int
	var mu sync.Mutex
	sem := make(chan struct{}, s.concurrency)
	var wg sync.WaitGroup

	for _, p := range proxies {
		wg.Add(1)
		sem <- struct{}{}
		go func(proxy proxymodel.ProxyPool) {
			defer wg.Done()
			defer func() { <-sem }()

			result := s.checkProxy(proxy.URL, proxy.Name)
			s.recordHealthCheck(proxy.ID, result)

			handled := false
			if s.runtimeSvc != nil {
				handled = s.runtimeSvc.OnHealthChanged(proxy.ID, result.Healthy)
			}
			if !handled {
				s.updateProxyHealth(proxy.ID, result)
			}

			mu.Lock()
			if result.Healthy {
				healthy++
			} else {
				unhealthy++
			}
			mu.Unlock()
		}(p)
	}
	wg.Wait()

	healthLog.Infof("健康检查完成: 健康 %d, 不健康 %d", healthy, unhealthy)
	return nil
}

// CronCheckAllProxies 定时健康检查（受 cronEnabled 门控，由 CronManager 调用，带 Redis 锁防多实例重复执行）
func (s *ProxyHealthService) CronCheckAllProxies() {
	started, err := s.tryLockedCheckAll("cron")
	if err != nil {
		healthLog.Warnf("定时健康检查执行失败: %v", err)
	}
	if !started {
		healthLog.Debugf("定时健康检查跳过: 已有检查进行中")
	}
}

// BatchCheckURLs 批量检查代理 URL（不需要先创建代理）
func (s *ProxyHealthService) BatchCheckURLs(urls []string) []map[string]interface{} {
	var results []map[string]interface{}
	var mu sync.Mutex
	sem := make(chan struct{}, s.concurrency)
	var wg sync.WaitGroup

	// 预分配结果切片
	results = make([]map[string]interface{}, len(urls))

	for i, u := range urls {
		wg.Add(1)
		sem <- struct{}{}
		go func(idx int, proxyURL string) {
			defer wg.Done()
			defer func() { <-sem }()

			start := time.Now()
			healthy, latencyMs, errMsg := s.doHealthCheck(proxyURL)

			mu.Lock()
			entry := map[string]interface{}{
				"url":       proxyURL,
				"healthy":   healthy,
				"latencyMs": latencyMs,
			}
			if errMsg != "" {
				entry["error"] = errMsg
			}
			results[idx] = entry
			mu.Unlock()
			_ = start
		}(i, u)
	}
	wg.Wait()

	return results
}

// QualityCheck 质量检测
func (s *ProxyHealthService) QualityCheck(proxyID int) (*QualityCheckResult, error) {
	var p proxymodel.ProxyPool
	if err := s.PoolService.Query().First(&p, proxyID).Error; err != nil {
		return nil, err
	}

	healthLog.Infof("开始质量检测: 代理 %d (%s)", proxyID, p.Name)

	var items []QualityCheckItem
	var exitIP, exitRegion string
	var baseLatency int64

	// 1. 基础连通性检测（获取出口 IP）
	baseItem := s.checkQualityTarget("base_connectivity", func() QualityCheckItem {
		start := time.Now()
		body, status, err := s.fetchViaProxy(p.URL, "http://ip-api.com/json/?fields=query,country,regionName", "GET", 8*time.Second, "", nil)
		latency := time.Since(start).Milliseconds()
		if err != nil {
			// fallback httpbin
			start2 := time.Now()
			body2, status2, err2 := s.fetchViaProxy(p.URL, "https://httpbin.org/ip", "GET", 8*time.Second, "", nil)
			latency2 := time.Since(start2).Milliseconds()
			if err2 != nil {
				return QualityCheckItem{Status: "fail", LatencyMs: latency2, Message: "无法获取出口 IP"}
			}
			var data2 map[string]interface{}
			if err := json.Unmarshal(body2, &data2); err != nil {
				return QualityCheckItem{Status: "fail", HTTPStatus: status2, LatencyMs: latency2, Message: "无法解析出口 IP 响应"}
			}
			if origin, ok := data2["origin"].(string); ok && origin != "" {
				exitIP = origin
				baseLatency = latency2
				return QualityCheckItem{Status: "pass", HTTPStatus: status2, LatencyMs: latency2, Message: fmt.Sprintf("出口 IP: %s (httpbin)", origin)}
			}
			return QualityCheckItem{Status: "fail", HTTPStatus: status2, LatencyMs: latency2, Message: "无法获取出口 IP"}
		}
		if status == 200 {
			var data map[string]interface{}
			if err := json.Unmarshal(body, &data); err != nil {
				return QualityCheckItem{Status: "fail", HTTPStatus: status, LatencyMs: latency, Message: "无法解析出口 IP 响应"}
			}
			if query, ok := data["query"].(string); ok && query != "" {
				exitIP = query
				var parts []string
				if c, ok := data["country"].(string); ok && c != "" {
					parts = append(parts, c)
				}
				if r, ok := data["regionName"].(string); ok && r != "" {
					parts = append(parts, r)
				}
				exitRegion = strings.Join(parts, " / ")
				baseLatency = latency
				return QualityCheckItem{Status: "pass", HTTPStatus: 200, LatencyMs: latency, Message: fmt.Sprintf("出口 IP: %s", query)}
			}
		}
		return QualityCheckItem{Status: "fail", HTTPStatus: status, LatencyMs: latency, Message: fmt.Sprintf("意外状态码 %d", status)}
	})
	items = append(items, baseItem)
	healthLog.Infof("质量检测 %s: 基础连通性 %s%s", p.Name, baseItem.Status, func() string {
		if exitIP != "" {
			return fmt.Sprintf(" (%s)", exitIP)
		}
		return ""
	}())

	// 2-5. 上游检测并行
	type upstream struct {
		target  string
		url     string
		method  string
		body    string
		headers map[string]string
		allowed []int
	}
	upstreams := []upstream{
		{target: "openai", url: "https://api.openai.com/v1/models", method: "GET", allowed: []int{200, 401}},
		{target: "anthropic", url: "https://api.anthropic.com/v1/messages", method: "GET", allowed: []int{401, 405, 400}},
		{target: "gemini", url: "https://generativelanguage.googleapis.com/$discovery/rest", method: "GET", allowed: []int{200}},
		{target: "codex", url: "https://codex.openai.com/v1/responses", method: "POST", body: "{}", headers: map[string]string{"content-type": "application/json"}, allowed: []int{401}},
	}

	upstreamItems := make([]QualityCheckItem, len(upstreams))
	var wg sync.WaitGroup
	for i, us := range upstreams {
		wg.Add(1)
		go func(idx int, u upstream) {
			defer wg.Done()
			upstreamItems[idx] = s.checkQualityTarget(u.target, func() QualityCheckItem {
				start := time.Now()
				_, status, err := s.fetchViaProxy(p.URL, u.url, u.method, 10*time.Second, u.body, u.headers)
				latency := time.Since(start).Milliseconds()
				if err != nil {
					return QualityCheckItem{Status: "fail", LatencyMs: latency, Message: truncate(err.Error(), 200)}
				}
				return judgeUpstream(status, latency, u.allowed)
			})
		}(i, us)
	}
	wg.Wait()
	items = append(items, upstreamItems...)

	// 计算总分和等级
	score := 100
	for _, item := range items {
		if item.Status == "warn" {
			score -= 10
		}
		if item.Status == "fail" {
			score -= 22
		}
	}
	if score < 0 {
		score = 0
	}

	grade := "F"
	switch {
	case score >= 90:
		grade = "A"
	case score >= 75:
		grade = "B"
	case score >= 60:
		grade = "C"
	case score >= 40:
		grade = "D"
	}

	var passCount, warnCount, failCount int
	for _, item := range items {
		switch item.Status {
		case "pass":
			passCount++
		case "warn":
			warnCount++
		case "fail":
			failCount++
		}
	}

	healthLog.Infof("质量检测完成 %s: %s(%d分) pass=%d warn=%d fail=%d", p.Name, grade, score, passCount, warnCount, failCount)

	return &QualityCheckResult{
		ProxyID:     proxyID,
		Score:       score,
		Grade:       grade,
		Summary:     fmt.Sprintf("通过 %d 项，告警 %d 项，失败 %d 项", passCount, warnCount, failCount),
		ExitIP:      exitIP,
		ExitRegion:  exitRegion,
		BaseLatency: baseLatency,
		CheckedAt:   time.Now().UnixMilli(),
		Items:       items,
	}, nil
}

// ========== 健康检查历史 ==========

// GetHealthHistory 获取健康检查历史
func (s *ProxyHealthService) GetHealthHistory(proxyID int) ([]HealthHistoryEntry, error) {
	if _, err := s.PoolService.GetByID(proxyID); err != nil {
		return nil, err
	}
	ctx := context.Background()
	redisKey := rediskey.ProxyHealthHistory(proxyID)
	list, err := rds.Client.LRange(ctx, redisKey, 0, -1).Result()
	if err != nil {
		return nil, err
	}
	var entries []HealthHistoryEntry
	for _, item := range list {
		var entry HealthHistoryEntry
		if err := json.Unmarshal([]byte(item), &entry); err != nil {
			return nil, err
		}
		if entry.Time != "" {
			entries = append(entries, entry)
		}
	}
	if entries == nil {
		entries = []HealthHistoryEntry{}
	}
	return entries, nil
}

// ClearHealthHistory 清除健康检查历史
func (s *ProxyHealthService) ClearHealthHistory(proxyID int) error {
	if _, err := s.PoolService.GetByID(proxyID); err != nil {
		return err
	}
	ctx := context.Background()
	redisKey := rediskey.ProxyHealthHistory(proxyID)
	return rds.Client.Del(ctx, redisKey).Err()
}

// ========== 内部方法 ==========

// checkProxy 执行单次健康检查
func (s *ProxyHealthService) checkProxy(proxyURL, proxyName string) *HealthCheckResult {
	requestCtx := map[string]interface{}{
		"url":    s.healthCheckURL,
		"method": "HEAD",
		"proxy":  maskProxyURL(proxyURL),
	}

	start := time.Now()
	client := s.buildHTTPClient(proxyURL, nil)

	req, err := http.NewRequest("HEAD", s.healthCheckURL, nil)
	if err != nil {
		latency := time.Since(start).Milliseconds()
		return &HealthCheckResult{Healthy: false, LatencyMs: latency, Error: err.Error(), Request: requestCtx}
	}

	ctx, cancel := context.WithTimeout(context.Background(), s.healthCheckTimeout)
	defer cancel()
	req = req.WithContext(ctx)

	resp, err := client.Do(req)
	latency := time.Since(start).Milliseconds()
	if err != nil {
		healthLog.Warnf("代理 %s (%s) 健康检查失败 [%dms]: %v", proxyName, proxyURL, latency, err)
		return &HealthCheckResult{Healthy: false, LatencyMs: latency, Error: err.Error(), Request: requestCtx}
	}
	defer resp.Body.Close()

	healthy := resp.StatusCode >= 200 && resp.StatusCode < 400
	healthLog.Debugf("代理 %s 检查完成: status=%d, healthy=%v, latency=%dms", proxyName, resp.StatusCode, healthy, latency)
	return &HealthCheckResult{Healthy: healthy, LatencyMs: latency, StatusCode: resp.StatusCode, Request: requestCtx}
}

// doHealthCheck 执行健康检查（简化版，给 batch check 用）
func (s *ProxyHealthService) doHealthCheck(proxyURL string) (bool, int64, string) {
	client := s.buildHTTPClient(proxyURL, nil)

	req, err := http.NewRequest("HEAD", s.healthCheckURL, nil)
	if err != nil {
		return false, 0, err.Error()
	}

	ctx, cancel := context.WithTimeout(context.Background(), s.healthCheckTimeout)
	defer cancel()
	req = req.WithContext(ctx)

	start := time.Now()
	resp, err := client.Do(req)
	latency := time.Since(start).Milliseconds()
	if err != nil {
		return false, latency, err.Error()
	}
	defer resp.Body.Close()

	healthy := resp.StatusCode >= 200 && resp.StatusCode < 400
	return healthy, latency, ""
}

// updateProxyHealth 更新代理健康状态到数据库
func (s *ProxyHealthService) updateProxyHealth(proxyID int, result *HealthCheckResult) {
	now := time.Now().UTC()
	updates := map[string]interface{}{
		"last_health_check": now,
	}
	if result.Healthy {
		updates["is_healthy"] = 1
		updates["health_check_failures"] = 0
	} else {
		// 增加失败次数，3 次后标记不健康
		if err := s.DB.Exec("UPDATE biz_proxy SET health_check_failures = health_check_failures + 1, last_health_check = ? WHERE id = ?", now, proxyID).Error; err != nil {
			healthLog.Errorf("更新代理健康失败次数失败 proxy=%d: %v", proxyID, err)
			return
		}
		if err := s.DB.Exec("UPDATE biz_proxy SET is_healthy = 0 WHERE id = ? AND health_check_failures >= 3", proxyID).Error; err != nil {
			healthLog.Errorf("标记代理不健康失败 proxy=%d: %v", proxyID, err)
		}
		return
	}
	if err := s.DB.Model(&proxymodel.ProxyPool{}).Where("id = ?", proxyID).Updates(updates).Error; err != nil {
		healthLog.Errorf("更新代理健康状态失败 proxy=%d: %v", proxyID, err)
	}
}

// recordHealthCheck 记录健康检查历史到 Redis
func (s *ProxyHealthService) recordHealthCheck(proxyID int, result *HealthCheckResult) {
	ctx := context.Background()
	redisKey := rediskey.ProxyHealthHistory(proxyID)

	entry := HealthHistoryEntry{
		Time:       time.Now().UTC().Format(time.RFC3339),
		Healthy:    result.Healthy,
		LatencyMs:  result.LatencyMs,
		StatusCode: result.StatusCode,
		Error:      result.Error,
		Request:    result.Request,
	}
	data, err := json.Marshal(entry)
	if err != nil {
		return
	}

	pipe := rds.Client.Pipeline()
	pipe.LPush(ctx, redisKey, string(data))
	pipe.LTrim(ctx, redisKey, 0, healthHistoryMax-1)
	pipe.Expire(ctx, redisKey, rediskey.TTLProxyHealthHistory)
	if _, err := pipe.Exec(ctx); err != nil {
		healthLog.Warnf("记录健康检查历史失败: %v", err)
	}
}

// applyTransportConfig 将 TransportConfig 应用到 http.Transport
func applyTransportConfig(transport *http.Transport, tc *proxycore.TransportConfig) {
	if tc == nil {
		return
	}
	if tc.Connections != nil {
		transport.MaxIdleConnsPerHost = *tc.Connections
	}
	if tc.KeepAliveTimeout != nil {
		transport.IdleConnTimeout = time.Duration(*tc.KeepAliveTimeout) * time.Millisecond
	}
	if tc.HeadersTimeout != nil {
		transport.ResponseHeaderTimeout = time.Duration(*tc.HeadersTimeout) * time.Millisecond
	}
	dialer := &net.Dialer{Timeout: 10 * time.Second}
	if tc.TcpKeepAlive != nil && *tc.TcpKeepAlive {
		keepAliveDelay := 30 * time.Second
		if tc.TcpKeepAliveInitialDelay != nil {
			keepAliveDelay = time.Duration(*tc.TcpKeepAliveInitialDelay) * time.Millisecond
		}
		dialer.KeepAlive = keepAliveDelay
	} else if tc.TcpKeepAlive != nil && !*tc.TcpKeepAlive {
		dialer.KeepAlive = -1
	}
	transport.DialContext = dialer.DialContext
	if tc.AllowH2 != nil && !*tc.AllowH2 {
		transport.ForceAttemptHTTP2 = false
		transport.TLSNextProto = map[string]func(string, *tls.Conn) http.RoundTripper{}
	} else if tc.AllowH2 != nil && *tc.AllowH2 {
		transport.ForceAttemptHTTP2 = true
	}
}

func socksTLSTransportVerify(tc *proxycore.TransportConfig) bool {
	if tc == nil || tc.SocksTlsVerify == nil {
		return false
	}
	return *tc.SocksTlsVerify
}

// 支持 http/https/socks5 代理（socks4 已在配置层拒绝，残留 socks4 URL 落 default 由 Go 报错）
// buildProxyHTTPClient 构建代理 HTTP client（包级函数，供 runtime service 等共用）
func buildProxyHTTPClient(proxyURL string, timeout time.Duration) *http.Client {
	return buildProxyHTTPClientWithConfig(proxyURL, timeout, nil)
}

func buildProxyHTTPClientWithConfig(proxyURL string, timeout time.Duration, tc *proxycore.TransportConfig) *http.Client {
	return buildProxyHTTPClientFull(proxyURL, timeout, tc, nil)
}

// buildProxyHTTPClientFull 构建代理 HTTP client，可选 utls 指纹
func buildProxyHTTPClientFull(proxyURL string, timeout time.Duration, tc *proxycore.TransportConfig, tlsProfile *tlsfingerprint.Profile) *http.Client {
	// 连接池默认对齐 NestJS DEFAULT_TRANSPORT_CONFIG(connections=240)：裸 Transport 每 host 仅 2 条空闲连接，
	// 缓存复用的 client 在高并发下只能复用 2 条/上游、其余每请求重建握手。MaxIdleConns/TLSHandshakeTimeout 由本默认提供，
	// MaxIdleConnsPerHost/IdleConnTimeout 在 tc 带默认或配置时由 applyTransportConfig 覆盖。
	transport := &http.Transport{
		MaxIdleConns:        256,
		MaxIdleConnsPerHost: 240,
		IdleConnTimeout:     90 * time.Second,
		TLSHandshakeTimeout: 10 * time.Second,
	}
	applyTransportConfig(transport, tc)

	proxyU, err := url.Parse(proxyURL)
	if err != nil {
		return &http.Client{
			Transport: logger.NewLoggingTransport(transport, "ProxyRelay"),
			Timeout:   timeout,
		}
	}

	// utls 指纹模式：走 tlsfingerprint.ConfigureTransportTLS
	if tlsProfile != nil {
		// socks5:// 自动升级为 socks5h:// 避免 DNS 泄漏
		if strings.ToLower(proxyU.Scheme) == "socks5" {
			proxyU.Scheme = "socks5h"
		}
		if strings.ToLower(proxyU.Scheme) == "socks5+tls" {
			transport.ForceAttemptHTTP2 = false
			transport.TLSNextProto = map[string]func(string, *tls.Conn) http.RoundTripper{}
			dialer := tlsfingerprint.NewSOCKS5TLSProxyDialer(tlsProfile, proxyU, tlsfingerprint.SOCKSTLSOptions{
				RejectUnauthorized: socksTLSTransportVerify(tc),
				Timeout:            30 * time.Second,
			})
			transport.DialTLSContext = dialer.DialTLSContext
		} else {
			tlsfingerprint.ConfigureTransportTLS(transport, tlsProfile, proxyU)
		}
		return &http.Client{
			Transport: logger.NewLoggingTransport(transport, "ProxyRelayTLS"),
			Timeout:   timeout,
		}
	}

	// 普通模式：原有逻辑
	scheme := strings.ToLower(proxyU.Scheme)
	switch {
	case scheme == "socks5" || scheme == "socks5h":
		auth := &socksProxy.Auth{}
		if proxyU.User != nil {
			auth.User = proxyU.User.Username()
			auth.Password, _ = proxyU.User.Password()
		}
		dialer, dialErr := socksProxy.SOCKS5("tcp", proxyU.Host, auth, socksProxy.Direct)
		if dialErr == nil {
			transport.DialContext = func(ctx context.Context, network, addr string) (net.Conn, error) {
				return dialer.Dial(network, addr)
			}
		}
	case scheme == "socks5+tls":
		transport.DialContext = func(ctx context.Context, network, addr string) (net.Conn, error) {
			return tlsfingerprint.DialSOCKS5TLSContext(ctx, proxyU, addr, tlsfingerprint.SOCKSTLSOptions{
				RejectUnauthorized: socksTLSTransportVerify(tc),
				Timeout:            30 * time.Second,
			})
		}
	default:
		transport.Proxy = http.ProxyURL(proxyU)
	}
	return &http.Client{
		Transport: logger.NewLoggingTransport(transport, "ProxyRelay"),
		Timeout:   timeout,
	}
}

func (s *ProxyHealthService) buildHTTPClient(proxyURL string, tc *proxycore.TransportConfig) *http.Client {
	transport := &http.Transport{}
	applyTransportConfig(transport, tc)

	proxyU, err := url.Parse(proxyURL)
	if err == nil {
		scheme := strings.ToLower(proxyU.Scheme)
		switch {
		case scheme == "socks5" || scheme == "socks5h":
			auth := &socksProxy.Auth{}
			if proxyU.User != nil {
				auth.User = proxyU.User.Username()
				auth.Password, _ = proxyU.User.Password()
			}
			dialer, dialErr := socksProxy.SOCKS5("tcp", proxyU.Host, auth, socksProxy.Direct)
			if dialErr == nil {
				transport.DialContext = func(ctx context.Context, network, addr string) (net.Conn, error) {
					return dialer.Dial(network, addr)
				}
			}
		case scheme == "socks5+tls":
			transport.DialContext = func(ctx context.Context, network, addr string) (net.Conn, error) {
				return tlsfingerprint.DialSOCKS5TLSContext(ctx, proxyU, addr, tlsfingerprint.SOCKSTLSOptions{
					RejectUnauthorized: socksTLSTransportVerify(tc),
					Timeout:            30 * time.Second,
				})
			}
		default:
			transport.Proxy = http.ProxyURL(proxyU)
		}
	}

	return &http.Client{
		Transport: logger.NewLoggingTransport(transport, "ProxyHealth"),
		Timeout:   s.healthCheckTimeout,
		CheckRedirect: func(req *http.Request, via []*http.Request) error {
			if len(via) >= 1 {
				return http.ErrUseLastResponse
			}
			return nil
		},
	}
}

// fetchViaProxy 通过代理发起 HTTP 请求
func (s *ProxyHealthService) fetchViaProxy(proxyURL, targetURL, method string, timeout time.Duration, body string, headers map[string]string) ([]byte, int, error) {
	transport := &http.Transport{}
	proxyU, err := url.Parse(proxyURL)
	if err == nil {
		scheme := strings.ToLower(proxyU.Scheme)
		switch {
		case scheme == "socks5" || scheme == "socks5h":
			auth := &socksProxy.Auth{}
			if proxyU.User != nil {
				auth.User = proxyU.User.Username()
				auth.Password, _ = proxyU.User.Password()
			}
			dialer, dialErr := socksProxy.SOCKS5("tcp", proxyU.Host, auth, socksProxy.Direct)
			if dialErr == nil {
				transport.DialContext = func(ctx context.Context, network, addr string) (net.Conn, error) {
					return dialer.Dial(network, addr)
				}
			}
		case scheme == "socks5+tls":
			transport.DialContext = func(ctx context.Context, network, addr string) (net.Conn, error) {
				return tlsfingerprint.DialSOCKS5TLSContext(ctx, proxyU, addr, tlsfingerprint.SOCKSTLSOptions{
					RejectUnauthorized: false,
					Timeout:            timeout,
				})
			}
		default:
			transport.Proxy = func(req *http.Request) (*url.URL, error) {
				return url.Parse(proxyURL)
			}
		}
	}

	client := &http.Client{Transport: logger.NewLoggingTransport(transport, "ProxyHealth"), Timeout: timeout}

	var bodyReader io.Reader
	if body != "" {
		bodyReader = strings.NewReader(body)
	}
	req, err := http.NewRequest(method, targetURL, bodyReader)
	if err != nil {
		return nil, 0, err
	}
	for k, v := range headers {
		req.Header.Set(k, v)
	}

	resp, err := client.Do(req)
	if err != nil {
		return nil, 0, err
	}
	defer resp.Body.Close()

	respBody, err := io.ReadAll(resp.Body)
	if err != nil {
		return nil, resp.StatusCode, err
	}
	return respBody, resp.StatusCode, nil
}

// checkQualityTarget 单项质量检测包装（捕获 panic）
func (s *ProxyHealthService) checkQualityTarget(target string, fn func() QualityCheckItem) QualityCheckItem {
	defer func() {
		if r := recover(); r != nil {
			healthLog.Warnf("质量检测 %s panic: %v", target, r)
		}
	}()
	item := fn()
	item.Target = target
	return item
}

// judgeUpstream 上游状态码判定
func judgeUpstream(httpStatus int, latencyMs int64, allowedStatuses []int) QualityCheckItem {
	if httpStatus == 403 {
		return QualityCheckItem{Status: "fail", HTTPStatus: httpStatus, LatencyMs: latencyMs, Message: "IP 被封禁"}
	}
	if httpStatus == 429 {
		return QualityCheckItem{Status: "warn", HTTPStatus: httpStatus, LatencyMs: latencyMs, Message: "被限流 (429)"}
	}
	for _, allowed := range allowedStatuses {
		if httpStatus == allowed {
			status := "warn"
			msg := fmt.Sprintf("可达 (%d)", httpStatus)
			if httpStatus >= 200 && httpStatus < 300 {
				status = "pass"
				msg = "正常"
			}
			return QualityCheckItem{Status: status, HTTPStatus: httpStatus, LatencyMs: latencyMs, Message: msg}
		}
	}
	return QualityCheckItem{Status: "fail", HTTPStatus: httpStatus, LatencyMs: latencyMs, Message: fmt.Sprintf("非预期状态码 %d", httpStatus)}
}

// maskProxyURL 脱敏代理 URL（去除凭据）
func maskProxyURL(rawURL string) string {
	u, err := url.Parse(rawURL)
	if err != nil {
		return rawURL
	}
	if u.User != nil {
		u.User = url.UserPassword("***", "***")
	}
	return u.String()
}

// truncate 截断字符串
func truncate(s string, maxLen int) string {
	if len(s) <= maxLen {
		return s
	}
	return s[:maxLen]
}
