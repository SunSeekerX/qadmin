package proxyservice

import (
	"context"
	"crypto/tls"
	"encoding/json"
	"fmt"
	"io"
	"math"
	"net"
	"net/http"
	"net/url"
	"strings"
	"time"

	proxycore "server_go/internal/biz/proxy_pool/core"
	socksProxy "golang.org/x/net/proxy"

	proxymodel "server_go/internal/biz/proxy_pool/model"
	"server_go/pkg/tlsfingerprint"
)

// runSocksDiagMode SOCKS 诊断模式
func (s *ProxyStressService) runSocksDiagMode(ctx context.Context, proxy proxymodel.ProxyPool, req StressTestRequest, onProgress ProgressCallback) (*StressTestResult, error) {
	proxyU, err := url.Parse(proxy.URL)
	if err != nil {
		return nil, fmt.Errorf("代理 URL 解析失败: %v", err)
	}
	scheme := strings.ToLower(proxyU.Scheme)
	if !strings.HasPrefix(scheme, "socks") {
		return nil, fmt.Errorf("SOCKS 诊断仅支持 SOCKS 代理，当前协议: %s", scheme)
	}
	tc := parseTransportConfigFromJSONMap(proxy.TransportConfig)

	result := &StressTestResult{
		SocksDiag: &SocksDiagResult{},
	}
	start := time.Now()
	totalSteps := 5
	currentStep := 0

	report := func(msg string) {
		currentStep++
		if onProgress != nil {
			onProgress(ProgressSnapshot{
				Type:      "progress",
				Completed: int64(currentStep),
				Total:     int64(totalSteps),
				ElapsedMs: time.Since(start).Milliseconds(),
				Data:      map[string]string{"phase": msg},
			})
		}
	}

	// 1. 握手延迟拆分
	report("握手延迟拆分")
	result.SocksDiag.HandshakeBreakdown = s.measureHandshake(ctx, proxyU, req)

	// 2. IP 轮转检测
	report("IP 轮转检测")
	result.SocksDiag.IPRotation = s.measureIPRotation(ctx, proxy.URL, tc, req)

	// 3. DNS 泄漏检测
	report("DNS 泄漏检测")
	result.SocksDiag.DNSLeak = s.measureDNSLeak(ctx, proxyU, tc, req)

	// 4. 长连接稳定性
	report("长连接稳定性")
	result.SocksDiag.KeepAlive = s.measureKeepAlive(ctx, proxyU, tc, req)

	// 5. 连接复用率
	report("连接复用测试")
	result.SocksDiag.ReuseTest = s.measureReuse(ctx, proxy.URL, req)

	result.DurationMs = time.Since(start).Milliseconds()
	result.Mode = string(StressModeSocksDiag)
	return result, nil
}

// measureHandshake 握手延迟拆分：TCP → SOCKS → TLS → 首字节
func (s *ProxyStressService) measureHandshake(ctx context.Context, proxyU *url.URL, req StressTestRequest) *HandshakeBreakdown {
	var tcpTotal, socksTotal, tlsTotal, fbTotal int64
	samples := 0
	targetHost := "www.google.com:443"

	for i := 0; i < req.SocksSamples; i++ {
		select {
		case <-ctx.Done():
			goto done
		default:
		}

		// TCP connect
		tcpStart := time.Now()
		conn, err := net.DialTimeout("tcp", proxyU.Host, 10*time.Second)
		tcpMs := time.Since(tcpStart).Milliseconds()
		if err != nil {
			continue
		}

		// SOCKS handshake
		socksStart := time.Now()
		auth := &socksProxy.Auth{}
		if proxyU.User != nil {
			auth.User = proxyU.User.Username()
			auth.Password, _ = proxyU.User.Password()
		}
		dialer, err := socksProxy.SOCKS5("tcp", proxyU.Host, auth, &directConnDialer{conn: conn})
		if err != nil {
			conn.Close()
			continue
		}
		socksConn, err := dialer.Dial("tcp", targetHost)
		socksMs := time.Since(socksStart).Milliseconds()
		if err != nil {
			conn.Close()
			continue
		}

		// TLS handshake
		tlsStart := time.Now()
		tlsConn := tls.Client(socksConn, &tls.Config{ServerName: "www.google.com"})
		err = tlsConn.HandshakeContext(ctx)
		tlsMs := time.Since(tlsStart).Milliseconds()
		if err != nil {
			socksConn.Close()
			continue
		}

		// First byte (send HEAD request)
		fbStart := time.Now()
		_, err = tlsConn.Write([]byte("HEAD / HTTP/1.1\r\nHost: www.google.com\r\nConnection: close\r\n\r\n"))
		if err == nil {
			buf := make([]byte, 1)
			tlsConn.SetReadDeadline(time.Now().Add(10 * time.Second))
			_, err = tlsConn.Read(buf)
		}
		fbMs := time.Since(fbStart).Milliseconds()
		tlsConn.Close()

		if err != nil {
			continue
		}

		tcpTotal += tcpMs
		socksTotal += socksMs
		tlsTotal += tlsMs
		fbTotal += fbMs
		samples++
	}
done:
	if samples == 0 {
		return &HandshakeBreakdown{Samples: 0}
	}
	return &HandshakeBreakdown{
		TCPConnectMs:     tcpTotal / int64(samples),
		SocksHandshakeMs: socksTotal / int64(samples),
		TLSHandshakeMs:   tlsTotal / int64(samples),
		FirstByteMs:      fbTotal / int64(samples),
		TotalMs:          (tcpTotal + socksTotal + tlsTotal + fbTotal) / int64(samples),
		Samples:          samples,
	}
}

// measureIPRotation IP 轮转检测
func (s *ProxyStressService) measureIPRotation(ctx context.Context, proxyURL string, tc *proxycore.TransportConfig, req StressTestRequest) *IPRotationResult {
	timeout := time.Duration(req.TimeoutSec) * time.Second
	client := buildStressHTTPClientWithConfig(proxyURL, timeout, tc)
	ipDist := make(map[string]int)
	samples := 0

	for i := 0; i < req.SocksSamples*2; i++ {
		select {
		case <-ctx.Done():
			goto done
		default:
		}

		httpReq, err := http.NewRequestWithContext(ctx, "GET", "http://ip-api.com/json/?fields=query", nil)
		if err != nil {
			continue
		}
		resp, err := client.Do(httpReq)
		if err != nil {
			continue
		}
		body, err := io.ReadAll(resp.Body)
		resp.Body.Close()
		if err != nil {
			continue
		}

		var data map[string]interface{}
		if err := json.Unmarshal(body, &data); err != nil {
			continue
		}
		if ip, ok := data["query"].(string); ok && ip != "" {
			ipDist[ip]++
			samples++
		}
		time.Sleep(200 * time.Millisecond)
	}
done:
	var uniqueIPs []string
	for ip := range ipDist {
		uniqueIPs = append(uniqueIPs, ip)
	}
	return &IPRotationResult{
		UniqueIPs: uniqueIPs,
		IPCount:   len(uniqueIPs),
		IPDist:    ipDist,
		Samples:   samples,
	}
}

// measureDNSLeak DNS 泄漏检测
func (s *ProxyStressService) measureDNSLeak(ctx context.Context, proxyU *url.URL, tc *proxycore.TransportConfig, req StressTestRequest) *DNSLeakResult {
	result := &DNSLeakResult{}

	// SOCKS5 模式（本地解析 DNS）
	localIP := s.resolveViaProxy(ctx, proxyU, tc, "www.google.com", false)
	result.Socks5Direct = localIP

	// SOCKS5h 模式（代理端解析 DNS）
	remoteIP := s.resolveViaProxy(ctx, proxyU, tc, "www.google.com", true)
	result.Socks5hProxy = remoteIP

	if localIP != "" && remoteIP != "" && localIP != remoteIP {
		result.LeakDetected = true
		result.Explanation = fmt.Sprintf("SOCKS5 本地解析得到 %s，SOCKS5h 代理解析得到 %s，DNS 解析路径不同", localIP, remoteIP)
	} else if localIP == remoteIP && localIP != "" {
		result.LeakDetected = false
		result.Explanation = "两种模式解析结果一致，无 DNS 泄漏"
	} else {
		result.Explanation = "检测不完整，部分请求失败"
	}
	return result
}

// measureKeepAlive 长连接稳定性
func (s *ProxyStressService) measureKeepAlive(ctx context.Context, proxyU *url.URL, tc *proxycore.TransportConfig, req StressTestRequest) *KeepAliveResult {
	result := &KeepAliveResult{DurationSec: req.KeepAliveSec}

	auth := &socksProxy.Auth{}
	if proxyU.User != nil {
		auth.User = proxyU.User.Username()
		auth.Password, _ = proxyU.User.Password()
	}
	var conn net.Conn
	var err error
	if strings.EqualFold(proxyU.Scheme, "socks5+tls") {
		conn, err = tlsfingerprint.DialSOCKS5TLSContext(ctx, proxyU, "www.google.com:443", tlsfingerprint.SOCKSTLSOptions{
			RejectUnauthorized: socksTLSTransportVerify(tc),
			Timeout:            10 * time.Second,
		})
	} else {
		dialer, dialerErr := socksProxy.SOCKS5("tcp", proxyU.Host, auth, socksProxy.Direct)
		if dialerErr != nil {
			result.Error = dialerErr.Error()
			return result
		}
		conn, err = dialer.Dial("tcp", "www.google.com:443")
	}
	if err != nil {
		result.Error = err.Error()
		return result
	}

	tlsConn := tls.Client(conn, &tls.Config{ServerName: "www.google.com"})
	if err := tlsConn.HandshakeContext(ctx); err != nil {
		conn.Close()
		result.Error = "TLS 握手失败: " + err.Error()
		return result
	}

	start := time.Now()
	deadline := time.After(time.Duration(req.KeepAliveSec) * time.Second)
	ticker := time.NewTicker(3 * time.Second)
	defer ticker.Stop()

	for {
		select {
		case <-ctx.Done():
			tlsConn.Close()
			return result
		case <-deadline:
			tlsConn.Close()
			result.Disconnected = false
			return result
		case <-ticker.C:
			_, err := tlsConn.Write([]byte("HEAD / HTTP/1.1\r\nHost: www.google.com\r\n\r\n"))
			result.RequestsSent++
			if err != nil {
				result.Disconnected = true
				result.DisconnectAt = time.Since(start).Milliseconds()
				result.Error = err.Error()
				tlsConn.Close()
				return result
			}
			buf := make([]byte, 512)
			tlsConn.SetReadDeadline(time.Now().Add(5 * time.Second))
			n, err := tlsConn.Read(buf)
			if err != nil {
				result.Disconnected = true
				result.DisconnectAt = time.Since(start).Milliseconds()
				result.Error = err.Error()
				tlsConn.Close()
				return result
			}
			if n > 0 {
				result.RequestsOK++
			}
		}
	}
}

// measureReuse 连接复用测试
func (s *ProxyStressService) measureReuse(ctx context.Context, proxyURL string, req StressTestRequest) *ReuseTestResult {
	timeout := time.Duration(req.TimeoutSec) * time.Second
	samples := req.SocksSamples

	// 每次新建连接（DisableKeepAlives）
	var newConnTotal int64
	newConnSamples := 0
	var reuseTotal int64
	reuseSamples := 0
	reuseClient := buildStressHTTPClient(proxyURL, timeout)

	for i := 0; i < samples; i++ {
		select {
		case <-ctx.Done():
			goto done
		default:
		}
		client := buildNoKeepAliveProxyClient(proxyURL, timeout)
		start := time.Now()
		httpReq, err := http.NewRequestWithContext(ctx, "HEAD", "https://www.google.com", nil)
		if err != nil {
			continue
		}
		resp, err := client.Do(httpReq)
		if err == nil {
			resp.Body.Close()
			newConnTotal += time.Since(start).Milliseconds()
			newConnSamples++
		}
	}

	// 复用连接
	for i := 0; i < samples; i++ {
		select {
		case <-ctx.Done():
			goto done
		default:
		}
		start := time.Now()
		httpReq, err := http.NewRequestWithContext(ctx, "HEAD", "https://www.google.com", nil)
		if err != nil {
			continue
		}
		resp, err := reuseClient.Do(httpReq)
		if err == nil {
			resp.Body.Close()
			reuseTotal += time.Since(start).Milliseconds()
			reuseSamples++
		}
	}

done:
	result := &ReuseTestResult{Samples: samples}
	if newConnSamples > 0 {
		result.NewConnAvgMs = newConnTotal / int64(newConnSamples)
	}
	if reuseSamples > 0 {
		result.ReuseAvgMs = reuseTotal / int64(reuseSamples)
	}
	if result.NewConnAvgMs > 0 && result.ReuseAvgMs > 0 {
		result.SpeedupPercent = math.Round(float64(result.NewConnAvgMs-result.ReuseAvgMs)/float64(result.NewConnAvgMs)*10000) / 100
	}
	return result
}

// buildNoKeepAliveProxyClient 构建禁用 keep-alive 的代理客户端
func buildNoKeepAliveProxyClient(proxyURL string, timeout time.Duration) *http.Client {
	transport := &http.Transport{DisableKeepAlives: true}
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
			transport.Proxy = http.ProxyURL(proxyU)
		}
	}
	return &http.Client{Transport: transport, Timeout: timeout}
}

// ========== 辅助 ==========

// resolveViaProxy 通过代理解析域名（测试 DNS 泄漏）
func (s *ProxyStressService) resolveViaProxy(ctx context.Context, proxyU *url.URL, tc *proxycore.TransportConfig, host string, remoteResolve bool) string {
	auth := &socksProxy.Auth{}
	if proxyU.User != nil {
		auth.User = proxyU.User.Username()
		auth.Password, _ = proxyU.User.Password()
	}

	var targetAddr string
	if remoteResolve {
		targetAddr = host + ":443"
	} else {
		ips, err := net.LookupHost(host)
		if err != nil || len(ips) == 0 {
			return ""
		}
		targetAddr = ips[0] + ":443"
	}

	var conn net.Conn
	var err error
	if strings.EqualFold(proxyU.Scheme, "socks5+tls") {
		conn, err = tlsfingerprint.DialSOCKS5TLSContext(ctx, proxyU, targetAddr, tlsfingerprint.SOCKSTLSOptions{
			RejectUnauthorized: socksTLSTransportVerify(tc),
			Timeout:            10 * time.Second,
		})
	} else {
		dialer, dialerErr := socksProxy.SOCKS5("tcp", proxyU.Host, auth, socksProxy.Direct)
		if dialerErr != nil {
			return ""
		}
		conn, err = dialer.Dial("tcp", targetAddr)
	}
	if err != nil {
		return ""
	}
	defer conn.Close()

	if addr, ok := conn.RemoteAddr().(*net.TCPAddr); ok {
		return addr.IP.String()
	}
	return targetAddr
}

// directConnDialer 用已有连接作为 dialer（给握手拆分用）
type directConnDialer struct {
	conn net.Conn
	used bool
}

func (d *directConnDialer) Dial(network, addr string) (net.Conn, error) {
	if d.used {
		return nil, fmt.Errorf("already used")
	}
	d.used = true
	return d.conn, nil
}
