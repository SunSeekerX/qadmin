package ssrfguard

import (
	"context"
	"crypto/tls"
	"errors"
	"fmt"
	"net"
	"net/http"
	"net/netip"
	"net/url"
	"strings"
	"time"
)

// ErrSSRFBlocked 标识目标地址被 SSRF 防护策略拦截
var ErrSSRFBlocked = errors.New("SSRF blocked")

// blockedPrefixes 覆盖私网、回环、链路本地、CGNAT、文档、保留、组播及云元数据网段
var blockedPrefixes = mustParsePrefixes([]string{
	// IPv4
	"0.0.0.0/8",       // Unspecified / Current network
	"10.0.0.0/8",      // RFC 1918
	"100.64.0.0/10",   // CGNAT (RFC 6598)
	"127.0.0.0/8",     // Loopback
	"169.254.0.0/16",  // Link-local / Cloud IMDS (169.254.169.254)
	"172.16.0.0/12",   // RFC 1918
	"192.0.0.0/24",    // IETF Protocol Assignments
	"192.0.2.0/24",    // TEST-NET-1
	"192.168.0.0/16",  // RFC 1918
	"198.18.0.0/15",   // Benchmarking
	"198.51.100.0/24", // TEST-NET-2
	"203.0.113.0/24",  // TEST-NET-3
	"224.0.0.0/4",     // Multicast
	"240.0.0.0/4",     // Reserved & Broadcast
	// IPv6
	"::/128",        // Unspecified
	"::1/128",       // Loopback
	"100::/64",      // Discard-Only
	"64:ff9b::/96",  // NAT64 Well-Known Prefix
	"64:ff9b:1::/48", // NAT64 Local-Use Prefix
	"2001:db8::/32", // Documentation
	"fc00::/7",      // ULA (含 AWS IPv6 IMDS fd00:ec2::254)
	"fe80::/10",     // Link-local
	"fec0::/10",     // Deprecated Site-local
	"ff00::/8",      // Multicast
})

func mustParsePrefixes(cidrs []string) []netip.Prefix {
	out := make([]netip.Prefix, 0, len(cidrs))
	for _, c := range cidrs {
		out = append(out, netip.MustParsePrefix(c))
	}
	return out
}

// IsBlocked 判断错误是否由 SSRF 防护拦截导致
func IsBlocked(err error) bool {
	return errors.Is(err, ErrSSRFBlocked)
}

// IsBlockedAddr 判断单个 netip.Addr 是否属于禁止访问的私网/回环/链路本地/元数据/保留地址
func IsBlockedAddr(addr netip.Addr) bool {
	if !addr.IsValid() {
		return true
	}
	// 带 zone 的 IPv6（如 fe80::1%eth0）一律拦截
	if addr.Zone() != "" {
		return true
	}
	// 自动解包 IPv4-mapped IPv6（如 ::ffff:127.0.0.1 / ::ffff:169.254.169.254）
	addr = addr.Unmap()
	if addr.IsPrivate() || addr.IsLoopback() || addr.IsLinkLocalUnicast() ||
		addr.IsLinkLocalMulticast() || addr.IsMulticast() || addr.IsUnspecified() ||
		addr.IsInterfaceLocalMulticast() {
		return true
	}
	for _, p := range blockedPrefixes {
		if p.Contains(addr) {
			return true
		}
	}
	return false
}

// IsBlockedIP 判断 IP 字符串是否属于禁止访问网段
func IsBlockedIP(raw string) bool {
	clean := strings.TrimSpace(strings.Trim(raw, "[]"))
	addr, err := netip.ParseAddr(clean)
	if err != nil {
		return false
	}
	return IsBlockedAddr(addr)
}

// CleanHost 归一化并基础校验目标主机名（去除首尾空白及 IPv6 方括号，拒绝控制字符与路径注入符）
func CleanHost(rawHost string) (string, error) {
	h := strings.TrimSpace(rawHost)
	h = strings.TrimPrefix(h, "[")
	h = strings.TrimSuffix(h, "]")
	h = strings.TrimSuffix(h, ".")
	if h == "" {
		return "", fmt.Errorf("%w: empty host", ErrSSRFBlocked)
	}
	if strings.ContainsAny(h, " \t\r\n/@?#\\") {
		return "", fmt.Errorf("%w: invalid host %q", ErrSSRFBlocked, rawHost)
	}
	return h, nil
}

// IsBlockedHostname 字面量拦截 localhost、内网保留域及私网 IP 字面量（不做 DNS）
func IsBlockedHostname(hostname string) bool {
	h, err := CleanHost(hostname)
	if err != nil {
		return true
	}
	lower := strings.ToLower(h)
	if lower == "localhost" || strings.HasSuffix(lower, ".localhost") ||
		strings.HasSuffix(lower, ".local") || strings.HasSuffix(lower, ".internal") {
		return true
	}
	if addr, parseErr := netip.ParseAddr(h); parseErr == nil {
		return IsBlockedAddr(addr)
	}
	return false
}

// ResolveAndValidateHost 解析全部 A/AAAA 记录并逐一校验非私网/回环/链路本地/云元数据；
// 任一 IP 命中拦截或无法解析即拒绝，返回已校验的安全 IP 列表供连接期 pin 使用。
func ResolveAndValidateHost(ctx context.Context, rawHost string) ([]netip.Addr, error) {
	h, err := CleanHost(rawHost)
	if err != nil {
		return nil, err
	}
	if IsBlockedHostname(h) {
		return nil, fmt.Errorf("%w: blocked host %s", ErrSSRFBlocked, h)
	}
	// IP 字面量直接校验并返回，不触发 DNS
	if addr, parseErr := netip.ParseAddr(h); parseErr == nil {
		if IsBlockedAddr(addr) {
			return nil, fmt.Errorf("%w: blocked IP %s", ErrSSRFBlocked, addr)
		}
		return []netip.Addr{addr.Unmap()}, nil
	}

	addrs, err := net.DefaultResolver.LookupNetIP(ctx, "ip", h)
	if err != nil || len(addrs) == 0 {
		return nil, fmt.Errorf("%w: DNS resolve failed for %s", ErrSSRFBlocked, h)
	}
	safe := make([]netip.Addr, 0, len(addrs))
	for _, addr := range addrs {
		if IsBlockedAddr(addr) {
			return nil, fmt.Errorf("%w: %s resolved to blocked IP %s", ErrSSRFBlocked, h, addr)
		}
		safe = append(safe, addr.Unmap())
	}
	return safe, nil
}

// ValidateURL 校验 URL 结构与 scheme 白名单（仅 http/https），并校验主机名与 DNS 解析结果
func ValidateURL(ctx context.Context, rawURL string) (*url.URL, []netip.Addr, error) {
	parsed, err := url.Parse(strings.TrimSpace(rawURL))
	if err != nil || parsed.Host == "" {
		return nil, nil, fmt.Errorf("%w: invalid url", ErrSSRFBlocked)
	}
	scheme := strings.ToLower(parsed.Scheme)
	if scheme != "http" && scheme != "https" {
		return nil, nil, fmt.Errorf("%w: unsupported scheme %q", ErrSSRFBlocked, parsed.Scheme)
	}
	addrs, err := ResolveAndValidateHost(ctx, parsed.Hostname())
	if err != nil {
		return nil, nil, err
	}
	return parsed, addrs, nil
}

// SafeDialContext 返回连接期 DNS 校验 + IP Pin 的 DialContext 函数，杜绝 DNS Rebinding
func SafeDialContext(baseDialer *net.Dialer) func(ctx context.Context, network, addr string) (net.Conn, error) {
	if baseDialer == nil {
		baseDialer = &net.Dialer{Timeout: 5 * time.Second}
	}
	return func(ctx context.Context, network, addr string) (net.Conn, error) {
		host, port, err := net.SplitHostPort(addr)
		if err != nil {
			return nil, fmt.Errorf("%w: invalid address %s", ErrSSRFBlocked, addr)
		}
		addrs, err := ResolveAndValidateHost(ctx, host)
		if err != nil {
			return nil, err
		}
		var lastErr error
		for _, ip := range addrs {
			conn, dialErr := baseDialer.DialContext(ctx, network, net.JoinHostPort(ip.String(), port))
			if dialErr == nil {
				return conn, nil
			}
			lastErr = dialErr
		}
		if lastErr != nil {
			return nil, lastErr
		}
		return nil, fmt.Errorf("%w: no reachable safe IP for %s", ErrSSRFBlocked, host)
	}
}

// SafeHTTPClient 构造具备连接期 IP Pin 且禁止重定向的 SSRF 安全 HTTP 客户端
func SafeHTTPClient(timeout time.Duration) *http.Client {
	if timeout <= 0 {
		timeout = 5 * time.Second
	}
	transport := &http.Transport{
		DialContext:           SafeDialContext(&net.Dialer{Timeout: timeout}),
		TLSHandshakeTimeout:   timeout,
		ResponseHeaderTimeout: timeout,
		DisableKeepAlives:     true,
		Proxy:                 nil, // 禁止读取环境代理绕过 SSRF 校验
	}
	return &http.Client{
		Timeout:   timeout,
		Transport: transport,
		CheckRedirect: func(req *http.Request, via []*http.Request) error {
			return http.ErrUseLastResponse
		},
	}
}

// SafeDialTLS 先解析校验全部 A/AAAA IP，再 pin 到已校验 IP 建连并完成 TLS 握手（保留原 host 作为 SNI）
func SafeDialTLS(ctx context.Context, rawHost string, port int, timeout time.Duration, tlsCfg *tls.Config) (*tls.Conn, error) {
	if port < 1 || port > 65535 {
		return nil, fmt.Errorf("invalid port: %d", port)
	}
	host, err := CleanHost(rawHost)
	if err != nil {
		return nil, err
	}
	if timeout <= 0 {
		timeout = 10 * time.Second
	}
	dialCtx, cancel := context.WithTimeout(ctx, timeout)
	defer cancel()

	addrs, err := ResolveAndValidateHost(dialCtx, host)
	if err != nil {
		return nil, err
	}

	baseDialer := &net.Dialer{Timeout: timeout}
	var rawConn net.Conn
	var lastErr error
	portStr := fmt.Sprintf("%d", port)
	for _, ip := range addrs {
		c, dialErr := baseDialer.DialContext(dialCtx, "tcp", net.JoinHostPort(ip.String(), portStr))
		if dialErr == nil {
			rawConn = c
			break
		}
		lastErr = dialErr
	}
	if rawConn == nil {
		if lastErr != nil {
			return nil, lastErr
		}
		return nil, fmt.Errorf("%w: no reachable safe IP for %s", ErrSSRFBlocked, host)
	}

	cfg := &tls.Config{}
	if tlsCfg != nil {
		cfg = tlsCfg.Clone()
	}
	if cfg.ServerName == "" {
		cfg.ServerName = host
	}

	tlsConn := tls.Client(rawConn, cfg)
	if err := tlsConn.HandshakeContext(dialCtx); err != nil {
		_ = rawConn.Close()
		return nil, err
	}
	return tlsConn, nil
}
