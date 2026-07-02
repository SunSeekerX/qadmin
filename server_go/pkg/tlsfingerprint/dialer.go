package tlsfingerprint

import (
	"bufio"
	"context"
	"crypto/tls"
	"encoding/base64"
	"fmt"
	"log/slog"
	"net"
	"net/http"
	"net/url"
	"strings"
	"time"

	utls "github.com/refraction-networking/utls"
	"golang.org/x/net/proxy"
)

// bufferedConn 包装 bufio.Reader + net.Conn，防止 CONNECT 响应读取后 bufio 预读的字节丢失
type bufferedConn struct {
	r *bufio.Reader
	net.Conn
}

func (c *bufferedConn) Read(b []byte) (int, error) { return c.r.Read(b) }

type SOCKSTLSOptions struct {
	RejectUnauthorized bool
	Timeout            time.Duration
}

// Dialer 直连 TLS 指纹 dialer
type Dialer struct {
	profile    *Profile
	baseDialer func(ctx context.Context, network, addr string) (net.Conn, error)
}

func NewDialer(profile *Profile, baseDialer func(ctx context.Context, network, addr string) (net.Conn, error)) *Dialer {
	if baseDialer == nil {
		baseDialer = (&net.Dialer{}).DialContext
	}
	return &Dialer{profile: profile, baseDialer: baseDialer}
}

func (d *Dialer) DialTLSContext(ctx context.Context, network, addr string) (net.Conn, error) {
	conn, err := d.baseDialer(ctx, network, addr)
	if err != nil {
		return nil, err
	}
	return performTLSHandshake(ctx, conn, d.profile, addr)
}

// HTTPProxyDialer HTTP/HTTPS CONNECT 隧道 + TLS 指纹
type HTTPProxyDialer struct {
	profile   *Profile
	proxyURL  *url.URL
	proxyTLS  bool // 代理自身是否需要 TLS（https:// 代理）
}

func NewHTTPProxyDialer(profile *Profile, proxyURL *url.URL, proxyTLS bool) *HTTPProxyDialer {
	return &HTTPProxyDialer{profile: profile, proxyURL: proxyURL, proxyTLS: proxyTLS}
}

func (d *HTTPProxyDialer) DialTLSContext(ctx context.Context, network, addr string) (net.Conn, error) {
	defaultPort := "80"
	if d.proxyTLS {
		defaultPort = "443"
	}
	proxyAddr := d.proxyURL.Host
	if d.proxyURL.Port() == "" {
		proxyAddr = net.JoinHostPort(d.proxyURL.Hostname(), defaultPort)
	}

	dialer := &net.Dialer{}
	rawConn, err := dialer.DialContext(ctx, "tcp", proxyAddr)
	if err != nil {
		return nil, fmt.Errorf("connect to proxy: %w", err)
	}

	// https:// 代理：先和代理自身做标准 TLS 握手（用 stdlib tls，不用 utls）
	var conn net.Conn = rawConn
	if d.proxyTLS {
		proxyTLSConn := tls.Client(rawConn, &tls.Config{
			ServerName: d.proxyURL.Hostname(),
		})
		if err := proxyTLSConn.HandshakeContext(ctx); err != nil {
			rawConn.Close()
			return nil, fmt.Errorf("proxy TLS handshake: %w", err)
		}
		conn = proxyTLSConn
	}

	// 在（可能已加密的）连接上发 CONNECT
	req := &http.Request{
		Method: "CONNECT",
		URL:    &url.URL{Opaque: addr},
		Host:   addr,
		Header: make(http.Header),
	}
	if d.proxyURL.User != nil {
		username := d.proxyURL.User.Username()
		password, _ := d.proxyURL.User.Password()
		basicAuth := base64.StdEncoding.EncodeToString([]byte(username + ":" + password))
		req.Header.Set("Proxy-Authorization", "Basic "+basicAuth)
	}
	if err := req.Write(conn); err != nil {
		conn.Close()
		return nil, fmt.Errorf("write CONNECT request: %w", err)
	}

	br := bufio.NewReader(conn)
	resp, err := http.ReadResponse(br, req)
	if err != nil {
		conn.Close()
		return nil, fmt.Errorf("read CONNECT response: %w", err)
	}
	if resp.StatusCode != http.StatusOK {
		resp.Body.Close()
		conn.Close()
		return nil, fmt.Errorf("proxy CONNECT failed: %s", resp.Status)
	}

	// bufio.Reader 可能预读了超过 CONNECT 响应头的字节（TLS ServerHello 首包）
	// 用 bufferedConn 包装，确保预读数据不丢失
	tunnelConn := net.Conn(conn)
	if br.Buffered() > 0 {
		tunnelConn = &bufferedConn{r: br, Conn: conn}
	}

	return performTLSHandshake(ctx, tunnelConn, d.profile, addr)
}

// SOCKS5ProxyDialer SOCKS5 隧道 + TLS 指纹
type SOCKS5ProxyDialer struct {
	profile      *Profile
	proxyURL     *url.URL
	tlsToProxy   bool
	tlsProxyOpts SOCKSTLSOptions
}

func NewSOCKS5ProxyDialer(profile *Profile, proxyURL *url.URL) *SOCKS5ProxyDialer {
	return &SOCKS5ProxyDialer{profile: profile, proxyURL: proxyURL}
}

func NewSOCKS5TLSProxyDialer(profile *Profile, proxyURL *url.URL, opts SOCKSTLSOptions) *SOCKS5ProxyDialer {
	return &SOCKS5ProxyDialer{
		profile:      profile,
		proxyURL:     proxyURL,
		tlsToProxy:   true,
		tlsProxyOpts: opts,
	}
}

func (d *SOCKS5ProxyDialer) DialTLSContext(ctx context.Context, network, addr string) (net.Conn, error) {
	proxyAddr := d.proxyURL.Host

	var conn net.Conn
	var err error
	if d.tlsToProxy {
		conn, err = DialSOCKS5TLSContext(ctx, d.proxyURL, addr, d.tlsProxyOpts)
		if err != nil {
			return nil, err
		}
	} else {
		var auth *proxy.Auth
		if d.proxyURL.User != nil {
			username := d.proxyURL.User.Username()
			password, _ := d.proxyURL.User.Password()
			auth = &proxy.Auth{User: username, Password: password}
		}

		// golang.org/x/net/proxy.SOCKS5 的 Dial 会把 hostname 直接发给代理端解析 DNS
		// 所以 socks5 和 socks5h 行为一致（DNS 都在远端），无需区分
		socksDialer, dialerErr := proxy.SOCKS5("tcp", proxyAddr, auth, proxy.Direct)
		if dialerErr != nil {
			return nil, fmt.Errorf("create socks5 dialer: %w", dialerErr)
		}
		if ctxDialer, ok := socksDialer.(proxy.ContextDialer); ok {
			conn, err = ctxDialer.DialContext(ctx, "tcp", addr)
		} else {
			conn, err = socksDialer.Dial("tcp", addr)
		}
		if err != nil {
			return nil, fmt.Errorf("socks5 connect: %w", err)
		}
	}

	return performTLSHandshake(ctx, conn, d.profile, addr)
}

func DialSOCKS5TLSContext(ctx context.Context, proxyURL *url.URL, targetAddr string, opts SOCKSTLSOptions) (net.Conn, error) {
	if proxyURL == nil {
		return nil, fmt.Errorf("socks5+tls proxy url is nil")
	}
	proxyAddr := proxyURL.Host
	if proxyURL.Port() == "" {
		proxyAddr = net.JoinHostPort(proxyURL.Hostname(), "1080")
	}
	timeout := opts.Timeout
	if timeout <= 0 {
		timeout = 30 * time.Second
	}
	baseDialer := &net.Dialer{Timeout: timeout}
	rawConn, err := baseDialer.DialContext(ctx, "tcp", proxyAddr)
	if err != nil {
		return nil, fmt.Errorf("connect to socks5+tls proxy: %w", err)
	}

	tlsConn := tls.Client(rawConn, &tls.Config{
		ServerName:         proxyURL.Hostname(),
		InsecureSkipVerify: !opts.RejectUnauthorized,
	})
	if err := tlsConn.HandshakeContext(ctx); err != nil {
		rawConn.Close()
		return nil, fmt.Errorf("socks5+tls proxy handshake: %w", err)
	}
	if err := socks5HandshakeOnConn(tlsConn, targetAddr, proxyURL.User); err != nil {
		tlsConn.Close()
		return nil, err
	}
	return tlsConn, nil
}

func socks5HandshakeOnConn(conn net.Conn, targetAddr string, auth *url.Userinfo) error {
	host, portStr, err := net.SplitHostPort(targetAddr)
	if err != nil {
		return fmt.Errorf("socks5: invalid addr %s: %w", targetAddr, err)
	}
	port, err := net.LookupPort("tcp", portStr)
	if err != nil {
		return fmt.Errorf("socks5: invalid port %s: %w", portStr, err)
	}

	hasAuth := auth != nil && auth.Username() != ""
	if hasAuth {
		if _, err := conn.Write([]byte{0x05, 0x02, 0x00, 0x02}); err != nil {
			return fmt.Errorf("socks5: write auth methods: %w", err)
		}
	} else {
		if _, err := conn.Write([]byte{0x05, 0x01, 0x00}); err != nil {
			return fmt.Errorf("socks5: write auth methods: %w", err)
		}
	}
	buf := make([]byte, 2)
	if _, err := conn.Read(buf); err != nil {
		return fmt.Errorf("socks5: auth negotiate: %w", err)
	}
	if buf[0] != 0x05 {
		return fmt.Errorf("socks5: unexpected version %d", buf[0])
	}

	if buf[1] == 0x02 {
		if !hasAuth {
			return fmt.Errorf("socks5: server requires auth but no credentials")
		}
		user := auth.Username()
		pass, _ := auth.Password()
		authReq := []byte{0x01, byte(len(user))}
		authReq = append(authReq, []byte(user)...)
		authReq = append(authReq, byte(len(pass)))
		authReq = append(authReq, []byte(pass)...)
		if _, err := conn.Write(authReq); err != nil {
			return fmt.Errorf("socks5: write auth request: %w", err)
		}
		if _, err := conn.Read(buf); err != nil {
			return fmt.Errorf("socks5: auth response: %w", err)
		}
		if buf[1] != 0x00 {
			return fmt.Errorf("socks5: auth failed")
		}
	} else if buf[1] != 0x00 {
		return fmt.Errorf("socks5: unsupported auth method %d", buf[1])
	}

	req := []byte{0x05, 0x01, 0x00, 0x03, byte(len(host))}
	req = append(req, []byte(host)...)
	req = append(req, byte(port>>8), byte(port&0xff))
	if _, err := conn.Write(req); err != nil {
		return fmt.Errorf("socks5: write connect request: %w", err)
	}

	resp := make([]byte, 10)
	if _, err := conn.Read(resp); err != nil {
		return fmt.Errorf("socks5: connect response: %w", err)
	}
	if resp[1] != 0x00 {
		return fmt.Errorf("socks5: connect failed, code=%d", resp[1])
	}
	return nil
}

// performTLSHandshake 在已建立的 TCP 连接上执行 utls 握手
func performTLSHandshake(ctx context.Context, conn net.Conn, profile *Profile, addr string) (net.Conn, error) {
	host, _, err := net.SplitHostPort(addr)
	if err != nil {
		host = addr
	}

	spec := BuildClientHelloSpec(profile)

	tlsConn := utls.UClient(conn, &utls.Config{ServerName: host}, utls.HelloCustom)
	if err := tlsConn.ApplyPreset(spec); err != nil {
		conn.Close()
		return nil, fmt.Errorf("apply TLS preset: %w", err)
	}
	if err := tlsConn.HandshakeContext(ctx); err != nil {
		conn.Close()
		return nil, fmt.Errorf("TLS handshake: %w", err)
	}

	state := tlsConn.ConnectionState()
	slog.Debug("tls_fingerprint_handshake",
		"host", host,
		"version", state.Version,
		"cipher", state.CipherSuite,
		"alpn", state.NegotiatedProtocol)

	return tlsConn, nil
}

// ConfigureTransportTLS 给 http.Transport 注入 TLS 指纹 dialer
// proxyURL 为 nil 时直连；非 nil 时根据 scheme 选择代理 dialer
func ConfigureTransportTLS(transport *http.Transport, profile *Profile, proxyURL *url.URL) {
	// Go http.Transport 的 HTTP/2 实现要求连接类型为 *crypto/tls.Conn，
	// 但 utls 返回 *utls.UConn，类型断言失败导致 h2 无法启用。
	// 如果 Profile 的 ALPN 包含 "h2"（为了匹配浏览器 JA3 指纹），
	// 服务端可能协商 h2，但 Transport 无法发 h2 帧，请求会失败。
	// 需要 h2 指纹的场景应确保目标服务端支持 ALPN 降级到 http/1.1。
	transport.ForceAttemptHTTP2 = false
	transport.TLSNextProto = map[string]func(string, *tls.Conn) http.RoundTripper{}

	if proxyURL == nil {
		dialer := NewDialer(profile, nil)
		transport.DialTLSContext = dialer.DialTLSContext
		return
	}

	scheme := strings.ToLower(proxyURL.Scheme)
	switch scheme {
	case "socks5", "socks5h":
		d := NewSOCKS5ProxyDialer(profile, proxyURL)
		transport.DialTLSContext = d.DialTLSContext
	case "socks5+tls":
		d := NewSOCKS5TLSProxyDialer(profile, proxyURL, SOCKSTLSOptions{})
		transport.DialTLSContext = d.DialTLSContext
	case "http":
		d := NewHTTPProxyDialer(profile, proxyURL, false)
		transport.DialTLSContext = d.DialTLSContext
	case "https":
		d := NewHTTPProxyDialer(profile, proxyURL, true)
		transport.DialTLSContext = d.DialTLSContext
	}
}
