package tlsfingerprint

// Profile TLS 指纹配置，空切片字段 fallback 到内置默认值
type Profile struct {
	Name                string
	EnableGREASE        bool
	CipherSuites        []uint16
	Curves              []uint16
	PointFormats        []uint16
	SignatureAlgorithms []uint16
	ALPNProtocols       []string
	SupportedVersions   []uint16
	KeyShareGroups      []uint16
	PSKModes            []uint16
	Extensions          []uint16 // 扩展 ID 按发送顺序排列，控制 JA3
}

// Node.js 24.x 默认值（从 curl-impersonate 真实浏览器抓包）

// TLS 1.3 + ECDHE + Legacy RSA，顺序影响 JA3 hash
var DefaultCipherSuites = []uint16{
	// TLS 1.3
	0x1301, // TLS_AES_128_GCM_SHA256
	0x1302, // TLS_AES_256_GCM_SHA384
	0x1303, // TLS_CHACHA20_POLY1305_SHA256
	// ECDHE + AES-GCM
	0xc02b, // TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256
	0xc02f, // TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256
	0xc02c, // TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384
	0xc030, // TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384
	// ECDHE + ChaCha20
	0xcca9, // TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256
	0xcca8, // TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256
	// ECDHE + AES-CBC (legacy)
	0xc009, // TLS_ECDHE_ECDSA_WITH_AES_128_CBC_SHA
	0xc013, // TLS_ECDHE_RSA_WITH_AES_128_CBC_SHA
	0xc00a, // TLS_ECDHE_ECDSA_WITH_AES_256_CBC_SHA
	0xc014, // TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA
	// RSA + AES-GCM (non-PFS)
	0x009c, // TLS_RSA_WITH_AES_128_GCM_SHA256
	0x009d, // TLS_RSA_WITH_AES_256_GCM_SHA384
	// RSA + AES-CBC (legacy)
	0x002f, // TLS_RSA_WITH_AES_128_CBC_SHA
	0x0035, // TLS_RSA_WITH_AES_256_CBC_SHA
}

var DefaultCurves = []uint16{
	0x001d, // X25519
	0x0017, // secp256r1 (P-256)
	0x0018, // secp384r1 (P-384)
}

var DefaultPointFormats = []uint16{
	0x00, // uncompressed
}

var DefaultSignatureAlgorithms = []uint16{
	0x0403, // ecdsa_secp256r1_sha256
	0x0804, // rsa_pss_rsae_sha256
	0x0401, // rsa_pkcs1_sha256
	0x0503, // ecdsa_secp384r1_sha384
	0x0805, // rsa_pss_rsae_sha384
	0x0501, // rsa_pkcs1_sha384
	0x0806, // rsa_pss_rsae_sha512
	0x0601, // rsa_pkcs1_sha512
	0x0201, // rsa_pkcs1_sha1
}

var DefaultSupportedVersions = []uint16{
	0x0304, // TLS 1.3
	0x0303, // TLS 1.2
}

var DefaultKeyShareGroups = []uint16{
	0x001d, // X25519
}

var DefaultPSKModes = []uint16{
	0x01, // psk_dhe_ke
}

// Node.js 24.x 真实扩展顺序，14 个扩展
var DefaultExtensionOrder = []uint16{
	0,     // server_name (SNI)
	65037, // encrypted_client_hello (ECH GREASE)
	23,    // extended_master_secret
	65281, // renegotiation_info
	10,    // supported_groups
	11,    // ec_point_formats
	35,    // session_ticket
	16,    // application_layer_protocol_negotiation (ALPN)
	5,     // status_request (OCSP stapling)
	13,    // signature_algorithms
	18,    // signed_certificate_timestamp (SCT)
	51,    // key_share
	45,    // psk_key_exchange_modes
	43,    // supported_versions
}

// Resolve* 方法在 p == nil 时安全，返回默认值（Go nil receiver 惯用法）
func (p *Profile) ResolveCipherSuites() []uint16 {
	if p != nil && len(p.CipherSuites) > 0 {
		return p.CipherSuites
	}
	return DefaultCipherSuites
}

func (p *Profile) ResolveCurves() []uint16 {
	if p != nil && len(p.Curves) > 0 {
		return p.Curves
	}
	return DefaultCurves
}

func (p *Profile) ResolvePointFormats() []uint16 {
	if p != nil && len(p.PointFormats) > 0 {
		return p.PointFormats
	}
	return DefaultPointFormats
}

func (p *Profile) ResolveSignatureAlgorithms() []uint16 {
	if p != nil && len(p.SignatureAlgorithms) > 0 {
		return p.SignatureAlgorithms
	}
	return DefaultSignatureAlgorithms
}

func (p *Profile) ResolveALPNProtocols() []string {
	if p != nil && len(p.ALPNProtocols) > 0 {
		return p.ALPNProtocols
	}
	return []string{"http/1.1"}
}

func (p *Profile) ResolveSupportedVersions() []uint16 {
	if p != nil && len(p.SupportedVersions) > 0 {
		return p.SupportedVersions
	}
	return DefaultSupportedVersions
}

func (p *Profile) ResolveKeyShareGroups() []uint16 {
	if p != nil && len(p.KeyShareGroups) > 0 {
		return p.KeyShareGroups
	}
	return DefaultKeyShareGroups
}

func (p *Profile) ResolvePSKModes() []uint16 {
	if p != nil && len(p.PSKModes) > 0 {
		return p.PSKModes
	}
	return DefaultPSKModes
}

func (p *Profile) ResolveExtensions() []uint16 {
	if p != nil && len(p.Extensions) > 0 {
		return p.Extensions
	}
	return DefaultExtensionOrder
}

// IsGREASEValue 检测 GREASE 值 (RFC 8701): 高低字节相同且低半字节为 0x0a
// 匹配: 0x0a0a, 0x1a1a, 0x2a2a, ..., 0xfafa
func IsGREASEValue(v uint16) bool {
	return v&0x0f0f == 0x0a0a && v>>8 == v&0xff
}
