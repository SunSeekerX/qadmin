package proxyservice

import (
	"context"
	"fmt"
	"io"
	"math"
	"net"
	"net/http"
	"net/url"
	"sort"
	"strings"
	"sync"
	"time"

	proxycore "server_go/internal/biz/proxy_pool/core"
	socksProxy "golang.org/x/net/proxy"
	"server_go/pkg/tlsfingerprint"

	proxymodel "server_go/internal/biz/proxy_pool/model"
)

// buildStressHTTPClient 构建压测专用 HTTP 客户端（不带 LoggingTransport，避免日志配置污染结果）
func buildStressHTTPClient(proxyURL string, timeout time.Duration) *http.Client {
	return buildStressHTTPClientWithConfig(proxyURL, timeout, nil)
}

func buildStressHTTPClientWithConfig(proxyURL string, timeout time.Duration, tc *proxycore.TransportConfig) *http.Client {
	transport := &http.Transport{
		MaxIdleConnsPerHost: 256,
		IdleConnTimeout:     90 * time.Second,
	}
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
					Timeout:            timeout,
				})
			}
		default:
			transport.Proxy = http.ProxyURL(proxyU)
		}
	}
	return &http.Client{Transport: transport, Timeout: timeout}
}

// ========== 定量模式 ==========

func (s *ProxyStressService) runCountMode(ctx context.Context, proxy proxymodel.ProxyPool, req StressTestRequest, onProgress ProgressCallback) *StressTestResult {
	timeout := time.Duration(req.TimeoutSec) * time.Second
	client := buildStressHTTPClient(proxy.URL, timeout)
	collector := newLatencyCollector()

	start := time.Now()
	sem := make(chan struct{}, req.Concurrency)
	var wg sync.WaitGroup

	// 进度推送 ticker（用 done channel 确保退出）
	progressDone := make(chan struct{})
	ticker := time.NewTicker(time.Second)
	go func() {
		defer ticker.Stop()
		for {
			select {
			case <-progressDone:
				return
			case <-ctx.Done():
				return
			case <-ticker.C:
				if onProgress != nil {
					snap := collector.snapshot(start, int64(req.TotalCount), req.Concurrency)
					onProgress(snap)
				}
			}
		}
	}()

	for i := 0; i < req.TotalCount; i++ {
		select {
		case <-ctx.Done():
			goto done
		case sem <- struct{}{}:
		}
		wg.Add(1)
		go func() {
			defer wg.Done()
			defer func() { <-sem }()
			doRequest(ctx, client, req.Method, req.TargetURL, collector)
		}()
	}
done:
	wg.Wait()
	close(progressDone)
	elapsed := time.Since(start)
	return buildResult(collector, elapsed, req.Concurrency)
}

// ========== 定时模式 ==========

func (s *ProxyStressService) runDurationMode(ctx context.Context, proxy proxymodel.ProxyPool, req StressTestRequest, onProgress ProgressCallback) *StressTestResult {
	timeout := time.Duration(req.TimeoutSec) * time.Second
	client := buildStressHTTPClient(proxy.URL, timeout)
	collector := newLatencyCollector()
	duration := time.Duration(req.DurationSec) * time.Second

	start := time.Now()
	runCtx, cancel := context.WithTimeout(ctx, duration)
	defer cancel()

	sem := make(chan struct{}, req.Concurrency)
	var wg sync.WaitGroup

	// 进度推送
	ticker := time.NewTicker(time.Second)
	defer ticker.Stop()
	go func() {
		for {
			select {
			case <-runCtx.Done():
				return
			case <-ticker.C:
				if onProgress != nil {
					snap := collector.snapshot(start, 0, req.Concurrency)
					onProgress(snap)
				}
			}
		}
	}()

	for {
		select {
		case <-runCtx.Done():
			goto done
		case sem <- struct{}{}:
			wg.Add(1)
			go func() {
				defer wg.Done()
				defer func() { <-sem }()
				doRequest(runCtx, client, req.Method, req.TargetURL, collector)
			}()
		}
	}
done:
	wg.Wait()
	elapsed := time.Since(start)
	return buildResult(collector, elapsed, req.Concurrency)
}

// ========== 阶梯模式 ==========

func (s *ProxyStressService) runStepMode(ctx context.Context, proxy proxymodel.ProxyPool, req StressTestRequest, onProgress ProgressCallback) *StressTestResult {
	timeout := time.Duration(req.TimeoutSec) * time.Second
	client := buildStressHTTPClient(proxy.URL, timeout)

	var stepResults []StepResult
	allCollector := newLatencyCollector()
	totalStart := time.Now()

	for _, concurrency := range req.Steps {
		if concurrency < 1 {
			continue
		}
		select {
		case <-ctx.Done():
			goto done
		default:
		}

		stepCollector := newLatencyCollector()
		stepDuration := time.Duration(req.StepSeconds) * time.Second

		stressLog.Infof("阶梯压测: 代理=%s 并发=%d 持续=%ds", proxy.Name, concurrency, req.StepSeconds)

		stepStart := time.Now()
		stepCtx, stepCancel := context.WithTimeout(ctx, stepDuration)
		sem := make(chan struct{}, concurrency)
		var wg sync.WaitGroup

		// 进度推送
		go func(c int) {
			tick := time.NewTicker(time.Second)
			defer tick.Stop()
			for {
				select {
				case <-stepCtx.Done():
					return
				case <-tick.C:
					if onProgress != nil {
						snap := stepCollector.snapshot(stepStart, 0, c)
						snap.Type = "progress"
						onProgress(snap)
					}
				}
			}
		}(concurrency)

		func() {
			for {
				select {
				case <-stepCtx.Done():
					return
				case sem <- struct{}{}:
					wg.Add(1)
					go func() {
						defer wg.Done()
						defer func() { <-sem }()
						doRequest(stepCtx, client, req.Method, req.TargetURL, stepCollector)
					}()
				}
			}
		}()
		wg.Wait()
		stepCancel()
		stepElapsed := time.Since(stepStart)

		stepRes := buildStepResult(stepCollector, stepElapsed, concurrency)
		stepResults = append(stepResults, stepRes)
		allCollector.merge(stepCollector)

		if onProgress != nil {
			onProgress(ProgressSnapshot{Type: "step_complete", Data: stepRes})
		}
	}
done:
	totalElapsed := time.Since(totalStart)
	finalConcurrency := 0
	if len(stepResults) > 0 {
		finalConcurrency = stepResults[len(stepResults)-1].Concurrency
	}
	result := buildResult(allCollector, totalElapsed, finalConcurrency)
	result.Steps = stepResults
	return result
}

// ========== 探索模式 ==========

func (s *ProxyStressService) runExploreMode(ctx context.Context, proxy proxymodel.ProxyPool, req StressTestRequest, onProgress ProgressCallback) *StressTestResult {
	timeout := time.Duration(req.TimeoutSec) * time.Second
	client := buildStressHTTPClient(proxy.URL, timeout)

	var stepResults []StepResult
	allCollector := newLatencyCollector()
	totalStart := time.Now()
	maxConcurrency := 0

	// 总时间由 DurationSec 控制，用 context 硬约束所有子操作
	exploreCtx, exploreCancel := context.WithTimeout(ctx, time.Duration(req.DurationSec)*time.Second)
	defer exploreCancel()

	concurrency := 5
	for {
		select {
		case <-exploreCtx.Done():
			goto done
		default:
		}

		stepCollector := newLatencyCollector()
		stepDuration := time.Duration(req.StepSeconds) * time.Second

		stressLog.Infof("探索模式: 代理=%s 并发=%d", proxy.Name, concurrency)

		stepStart := time.Now()
		stepCtx, stepCancel := context.WithTimeout(exploreCtx, stepDuration)
		sem := make(chan struct{}, concurrency)
		var wg sync.WaitGroup

		go func(c int) {
			tick := time.NewTicker(time.Second)
			defer tick.Stop()
			for {
				select {
				case <-stepCtx.Done():
					return
				case <-tick.C:
					if onProgress != nil {
						snap := stepCollector.snapshot(stepStart, 0, c)
						snap.Type = "progress"
						onProgress(snap)
					}
				}
			}
		}(concurrency)

		func() {
			for {
				select {
				case <-stepCtx.Done():
					return
				case sem <- struct{}{}:
					wg.Add(1)
					go func() {
						defer wg.Done()
						defer func() { <-sem }()
						doRequest(stepCtx, client, req.Method, req.TargetURL, stepCollector)
					}()
				}
			}
		}()
		wg.Wait()
		stepCancel()
		stepElapsed := time.Since(stepStart)

		stepRes := buildStepResult(stepCollector, stepElapsed, concurrency)
		stepResults = append(stepResults, stepRes)
		allCollector.merge(stepCollector)

		if onProgress != nil {
			onProgress(ProgressSnapshot{Type: "step_complete", Data: stepRes})
		}

		// 检查停止条件
		if stepRes.ErrorRate > req.ErrorThreshold || stepRes.LatencyP95 > req.LatencyThreshold {
			stressLog.Infof("探索模式停止: 并发=%d 错误率=%.1f%% P95=%dms", concurrency, stepRes.ErrorRate, stepRes.LatencyP95)
			break
		}

		maxConcurrency = concurrency
		concurrency *= 2
	}
done:
	totalElapsed := time.Since(totalStart)
	finalConcurrency := maxConcurrency
	if finalConcurrency == 0 && len(stepResults) > 0 {
		finalConcurrency = stepResults[0].Concurrency
	}
	result := buildResult(allCollector, totalElapsed, finalConcurrency)
	result.Steps = stepResults
	result.MaxConcurrency = maxConcurrency
	return result
}

// ========== 带宽模式 ==========

func (s *ProxyStressService) runBandwidthMode(ctx context.Context, proxy proxymodel.ProxyPool, req StressTestRequest, onProgress ProgressCallback) *StressTestResult {
	timeout := time.Duration(req.TimeoutSec) * time.Second
	if timeout < 60*time.Second {
		timeout = 60 * time.Second
	}
	client := buildStressHTTPClient(proxy.URL, timeout)

	var speeds []float64
	var totalBytes int64
	var totalTimeMs int64
	collector := newLatencyCollector()
	start := time.Now()

	for i := 0; i < req.BandwidthSamples; i++ {
		select {
		case <-ctx.Done():
			goto done
		default:
		}

		dlStart := time.Now()
		httpReq, err := http.NewRequestWithContext(ctx, "GET", req.BandwidthURL, nil)
		if err != nil {
			collector.recordError("request_build", 0)
			continue
		}

		resp, err := client.Do(httpReq)
		if err != nil {
			latency := time.Since(dlStart).Milliseconds()
			collector.recordError(classifyError(err), latency)
			continue
		}

		if resp.StatusCode < 200 || resp.StatusCode >= 400 {
			io.Copy(io.Discard, resp.Body)
			resp.Body.Close()
			dlTime := time.Since(dlStart).Milliseconds()
			collector.recordError(fmt.Sprintf("http_%d", resp.StatusCode), dlTime)
			continue
		}

		n, err := io.Copy(io.Discard, resp.Body)
		resp.Body.Close()
		dlTime := time.Since(dlStart).Milliseconds()

		if err != nil {
			collector.recordError("download_error", dlTime)
			continue
		}

		collector.recordSuccess(dlTime)
		totalBytes += n
		totalTimeMs += dlTime

		if dlTime > 0 {
			mbps := float64(n) * 8 / (float64(dlTime) / 1000) / 1_000_000
			speeds = append(speeds, mbps)
		}

		if onProgress != nil {
			onProgress(ProgressSnapshot{
				Type:      "progress",
				Completed: int64(i + 1),
				Total:     int64(req.BandwidthSamples),
				ElapsedMs: time.Since(start).Milliseconds(),
			})
		}
	}
done:
	elapsed := time.Since(start)
	result := buildResult(collector, elapsed, 1)

	if len(speeds) > 0 {
		var sum, minS, maxS float64
		minS, maxS = speeds[0], speeds[0]
		for _, sp := range speeds {
			sum += sp
			if sp < minS {
				minS = sp
			}
			if sp > maxS {
				maxS = sp
			}
		}
		avg := sum / float64(len(speeds))
		var variance float64
		for _, sp := range speeds {
			diff := sp - avg
			variance += diff * diff
		}
		stdDev := math.Sqrt(variance / float64(len(speeds)))

		var speedBytesPerS int64
		if totalTimeMs > 0 {
			speedBytesPerS = totalBytes * 1000 / totalTimeMs
		}

		result.Bandwidth = &BandwidthResult{
			DownloadBytes:   totalBytes,
			DownloadTimeMs:  totalTimeMs,
			SpeedBytesPerS:  speedBytesPerS,
			SpeedMbps:       math.Round(avg*100) / 100,
			Samples:         len(speeds),
			SpeedMinMbps:    math.Round(minS*100) / 100,
			SpeedMaxMbps:    math.Round(maxS*100) / 100,
			SpeedAvgMbps:    math.Round(avg*100) / 100,
			SpeedStdDevMbps: math.Round(stdDev*100) / 100,
		}
	}
	return result
}

// ========== 工具函数 ==========

func doRequest(ctx context.Context, client *http.Client, method, targetURL string, collector *latencyCollector) {
	start := time.Now()
	req, err := http.NewRequestWithContext(ctx, method, targetURL, nil)
	if err != nil {
		collector.recordError("request_build", 0)
		return
	}
	resp, err := client.Do(req)
	latency := time.Since(start).Milliseconds()
	if err != nil {
		if ctx.Err() != nil {
			return
		}
		collector.recordError(classifyError(err), latency)
		return
	}
	io.Copy(io.Discard, resp.Body)
	resp.Body.Close()
	if resp.StatusCode >= 200 && resp.StatusCode < 400 {
		collector.recordSuccess(latency)
	} else {
		collector.recordError(fmt.Sprintf("http_%d", resp.StatusCode), latency)
	}
}

// ========== 延迟收集器 ==========

type latencyCollector struct {
	mu             sync.Mutex
	latencies      []int64
	successCount   int64
	failCount      int64
	errorBreakdown map[string]int64
}

func newLatencyCollector() *latencyCollector {
	return &latencyCollector{errorBreakdown: make(map[string]int64)}
}

func (c *latencyCollector) recordSuccess(latencyMs int64) {
	c.mu.Lock()
	c.latencies = append(c.latencies, latencyMs)
	c.successCount++
	c.mu.Unlock()
}

func (c *latencyCollector) recordError(errType string, latencyMs int64) {
	c.mu.Lock()
	if latencyMs > 0 {
		c.latencies = append(c.latencies, latencyMs)
	}
	c.failCount++
	c.errorBreakdown[errType]++
	c.mu.Unlock()
}

func (c *latencyCollector) merge(other *latencyCollector) {
	other.mu.Lock()
	defer other.mu.Unlock()
	c.mu.Lock()
	defer c.mu.Unlock()
	c.latencies = append(c.latencies, other.latencies...)
	c.successCount += other.successCount
	c.failCount += other.failCount
	for k, v := range other.errorBreakdown {
		c.errorBreakdown[k] += v
	}
}

func (c *latencyCollector) snapshot(start time.Time, total int64, concurrency int) ProgressSnapshot {
	c.mu.Lock()
	defer c.mu.Unlock()
	completed := c.successCount + c.failCount
	elapsed := time.Since(start).Seconds()
	var rps float64
	if elapsed > 0 {
		rps = float64(completed) / elapsed
	}
	var errorRate float64
	if completed > 0 {
		errorRate = float64(c.failCount) / float64(completed) * 100
	}
	var avgLatency, p95 int64
	if len(c.latencies) > 0 {
		sorted := make([]int64, len(c.latencies))
		copy(sorted, c.latencies)
		sort.Slice(sorted, func(i, j int) bool { return sorted[i] < sorted[j] })
		var sum int64
		for _, v := range sorted {
			sum += v
		}
		avgLatency = sum / int64(len(sorted))
		p95 = sorted[percentileIndex(len(sorted), 95)]
	}
	return ProgressSnapshot{
		Type:        "progress",
		Completed:   completed,
		Total:       total,
		RPS:         math.Round(rps*100) / 100,
		ErrorRate:   math.Round(errorRate*100) / 100,
		LatencyAvg:  avgLatency,
		LatencyP95:  p95,
		Concurrency: concurrency,
		ElapsedMs:   time.Since(start).Milliseconds(),
	}
}

// ========== 结果构建 ==========

func buildResult(c *latencyCollector, elapsed time.Duration, concurrency int) *StressTestResult {
	c.mu.Lock()
	defer c.mu.Unlock()
	total := c.successCount + c.failCount
	var errorRate float64
	if total > 0 {
		errorRate = float64(c.failCount) / float64(total) * 100
	}
	stats := computeLatencyStats(c.latencies)
	var rps float64
	if elapsed.Seconds() > 0 {
		rps = float64(total) / elapsed.Seconds()
	}
	return &StressTestResult{
		DurationMs:     elapsed.Milliseconds(),
		Concurrency:    concurrency,
		TotalRequests:  total,
		SuccessCount:   c.successCount,
		FailCount:      c.failCount,
		ErrorRate:      math.Round(errorRate*100) / 100,
		LatencyMin:     stats.min,
		LatencyAvg:     stats.avg,
		LatencyP50:     stats.p50,
		LatencyP95:     stats.p95,
		LatencyP99:     stats.p99,
		LatencyMax:     stats.max,
		LatencyStdDev:  math.Round(stats.stdDev*100) / 100,
		RPS:            math.Round(rps*100) / 100,
		ErrorBreakdown: c.errorBreakdown,
	}
}

func buildStepResult(c *latencyCollector, elapsed time.Duration, concurrency int) StepResult {
	c.mu.Lock()
	defer c.mu.Unlock()
	total := c.successCount + c.failCount
	var errorRate float64
	if total > 0 {
		errorRate = float64(c.failCount) / float64(total) * 100
	}
	stats := computeLatencyStats(c.latencies)
	var rps float64
	if elapsed.Seconds() > 0 {
		rps = float64(total) / elapsed.Seconds()
	}
	return StepResult{
		Concurrency:    concurrency,
		DurationMs:     elapsed.Milliseconds(),
		TotalRequests:  total,
		SuccessCount:   c.successCount,
		FailCount:      c.failCount,
		ErrorRate:      math.Round(errorRate*100) / 100,
		LatencyAvg:     stats.avg,
		LatencyP50:     stats.p50,
		LatencyP95:     stats.p95,
		LatencyP99:     stats.p99,
		LatencyMax:     stats.max,
		LatencyStdDev:  math.Round(stats.stdDev*100) / 100,
		RPS:            math.Round(rps*100) / 100,
		ErrorBreakdown: c.errorBreakdown,
	}
}

type latencyStats struct {
	min, avg, p50, p95, p99, max int64
	stdDev                       float64
}

func computeLatencyStats(latencies []int64) latencyStats {
	if len(latencies) == 0 {
		return latencyStats{}
	}
	sorted := make([]int64, len(latencies))
	copy(sorted, latencies)
	sort.Slice(sorted, func(i, j int) bool { return sorted[i] < sorted[j] })
	n := len(sorted)
	var sum int64
	for _, v := range sorted {
		sum += v
	}
	avg := sum / int64(n)
	var variance float64
	for _, v := range sorted {
		diff := float64(v) - float64(avg)
		variance += diff * diff
	}
	stdDev := math.Sqrt(variance / float64(n))
	return latencyStats{
		min:    sorted[0],
		avg:    avg,
		p50:    sorted[percentileIndex(n, 50)],
		p95:    sorted[percentileIndex(n, 95)],
		p99:    sorted[percentileIndex(n, 99)],
		max:    sorted[n-1],
		stdDev: stdDev,
	}
}

func percentileIndex(n, p int) int {
	idx := (n*p)/100 - 1
	if idx < 0 {
		return 0
	}
	if idx >= n {
		return n - 1
	}
	return idx
}

// ========== 错误分类 ==========

func classifyError(err error) string {
	msg := err.Error()
	switch {
	case containsAny(msg, "timeout", "deadline exceeded", "context deadline"):
		return "timeout"
	case containsAny(msg, "connection refused"):
		return "conn_refused"
	case containsAny(msg, "socks", "SOCKS"):
		return "socks_error"
	case containsAny(msg, "tls", "TLS", "certificate", "x509"):
		return "tls_error"
	case containsAny(msg, "no such host", "lookup"):
		return "dns_error"
	case containsAny(msg, "connection reset", "broken pipe", "EOF"):
		return "conn_reset"
	case containsAny(msg, "too many open"):
		return "fd_exhaustion"
	default:
		return "other"
	}
}

func containsAny(s string, substrs ...string) bool {
	for _, sub := range substrs {
		if strings.Contains(s, sub) {
			return true
		}
	}
	return false
}
