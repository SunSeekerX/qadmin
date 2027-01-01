package proxyservice

import (
	"encoding/json"
	"fmt"
	"net/http"
	"sync/atomic"
	"time"

	proxycore "server_go/internal/biz/proxy_pool/core"
	"server_go/pkg/tlsfingerprint"
)

type TLSProfileProvider interface {
	ResolveTLSProfile(tenantID, profileID int) *tlsfingerprint.Profile
	TLSVersion() int64
}

// cachedProxyClient 缓存的代理 client。configHash 管非指纹类配置（timeout/connections/keepAlive 等）变更失效；
// 指纹维度由 cacheKey 里的 effectiveProfileID + tlsVersion 负责。
type cachedProxyClient struct {
	client     *http.Client
	configHash string
	lastUsed   atomic.Int64 // unixnano，供空闲清理
}

// SetTLSProvider 注入 TLS 指纹解析能力（router 接线时传 HttpPoolService）
func (s *ProxyRuntimeService) SetTLSProvider(p TLSProfileProvider) { s.tlsProvider = p }

// BuildHTTPClientForProxy 构建代理 HTTP client（支持 HTTP/HTTPS/SOCKS5）
// 复用 proxy_health_service.buildHTTPClient 的逻辑，供 claude_auth 等模块使用
func (s *ProxyRuntimeService) BuildHTTPClientForProxy(proxyUrl string) *http.Client {
	return buildProxyHTTPClient(proxyUrl, 120*time.Second)
}

// BuildHTTPClientForProxyWithConfig 构建/复用带三级 transport config 的代理 HTTP client。
// channelTlsFpOverride: 渠道级 TLS 指纹覆写，优先于 proxy/group 级（对齐 NestJS getUndiciDispatcher）；0 表示不覆写。
// relayTimeout: client 级整体超时。转发热路径传 0（不设绝对超时，交给 per-request context，避免经代理长流被 120s 截断；对齐直连池 NewClient(0)）；
//
//	无 context 的冷路径（gpt token 刷新/账号管理/claude_auth OAuth）传 120s 保留超时兜底。
//
// 关键：按 proxyURL+proxyID+groupID+指纹(ID+内容版本)+timeout 缓存复用，避免每请求新建 transport 导致代理连接零复用。
func (s *ProxyRuntimeService) BuildHTTPClientForProxyWithConfig(tenantID int, proxyUrl string, proxyID, groupID, channelTlsFpOverride int, relayTimeout time.Duration) (*http.Client, error) {
	tc, err := s.ResolveTransportConfig(tenantID, proxyID, groupID)
	if err != nil {
		return nil, err
	}
	// 渠道级覆写优先于 proxy/group 级（对齐 NestJS: channelTlsFpOverride 覆盖 config.tlsFingerprintProfileId）
	effectiveProfileID := channelTlsFpOverride
	if effectiveProfileID == 0 && tc.TlsFingerprintProfileId != nil {
		effectiveProfileID = *tc.TlsFingerprintProfileId
	}
	var profile *tlsfingerprint.Profile
	var tlsVer int64
	if effectiveProfileID != 0 && s.tlsProvider != nil {
		profile = s.tlsProvider.ResolveTLSProfile(tenantID, effectiveProfileID)
		tlsVer = s.tlsProvider.TLSVersion()
	}
	// cacheKey 纳入 effectiveProfileID + tlsVer：同 ID 指纹内容被改 → 版本 +1 → key 变 → 强制重建
	// （对齐直连池 http_pool_service.go AcquireRelayClient 的 ":fp:v" 维度，覆盖"同 ID profile 内容变更"边界）
	// 再纳入 relayTimeout：同代理被热路径(0)与冷路径(120s)共用时各缓存一份，避免 client.Timeout 串味
	cacheKey := fmt.Sprintf("tenant%d|%s|%d|%d|fp%d|v%d|t%d", tenantID, proxyUrl, proxyID, groupID, effectiveProfileID, tlsVer, int64(relayTimeout))
	configHash := hashTransportConfig(&tc)
	if v, ok := s.proxyClientCache.Load(cacheKey); ok {
		entry := v.(*cachedProxyClient)
		if entry.configHash == configHash {
			entry.lastUsed.Store(time.Now().UnixNano())
			return entry.client, nil
		}
		entry.client.CloseIdleConnections() // 非指纹类配置变更：关旧空闲连接后重建（in-flight 不受影响）
	}
	client := buildProxyHTTPClientFull(proxyUrl, relayTimeout, &tc, profile)
	entry := &cachedProxyClient{client: client, configHash: configHash}
	entry.lastUsed.Store(time.Now().UnixNano())
	s.proxyClientCache.Store(cacheKey, entry)
	return client, nil
}

// BuildHTTPClientForProxyWithTLS 构建带 utls 指纹的代理 HTTP client（无缓存，当前无转发热路径调用方）
func (s *ProxyRuntimeService) BuildHTTPClientForProxyWithTLS(tenantID int, proxyUrl string, proxyID, groupID int, tlsProfile *tlsfingerprint.Profile) (*http.Client, error) {
	tc, err := s.ResolveTransportConfig(tenantID, proxyID, groupID)
	if err != nil {
		return nil, err
	}
	return buildProxyHTTPClientFull(proxyUrl, 120*time.Second, &tc, tlsProfile), nil
}

// hashTransportConfig 对传输层配置做稳定 hash（字段均为基本类型指针，JSON 串足够稳定）
func hashTransportConfig(tc *proxycore.TransportConfig) string {
	b, _ := json.Marshal(tc)
	return string(b)
}

// proxyClientCleanupLoop 周期回收长时间空闲的代理 client（指纹版本递增会留下旧 cacheKey，靠它清理，避免无界增长）
func (s *ProxyRuntimeService) proxyClientCleanupLoop() {
	ticker := time.NewTicker(5 * time.Minute)
	defer ticker.Stop()
	for {
		select {
		case <-s.ctx.Done():
			return
		case <-ticker.C:
			cutoff := time.Now().Add(-10 * time.Minute).UnixNano()
			s.proxyClientCache.Range(func(k, v interface{}) bool {
				entry := v.(*cachedProxyClient)
				if entry.lastUsed.Load() < cutoff {
					entry.client.CloseIdleConnections()
					s.proxyClientCache.Delete(k)
				}
				return true
			})
		}
	}
}
