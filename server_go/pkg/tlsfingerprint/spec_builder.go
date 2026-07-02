package tlsfingerprint

import (
	utls "github.com/refraction-networking/utls"
)

// BuildClientHelloSpec 从 Profile 构建 utls.ClientHelloSpec
// profile 为 nil 时安全：Resolve* 是指针接收器方法，内部检查 p != nil 后 fallback 默认值
func BuildClientHelloSpec(profile *Profile) *utls.ClientHelloSpec {
	cipherSuites := profile.ResolveCipherSuites()
	curves := toUTLSCurves(profile.ResolveCurves())
	pointFormats := toUint8Slice(profile.ResolvePointFormats())
	sigAlgs := toUTLSSigAlgs(profile.ResolveSignatureAlgorithms())
	alpn := profile.ResolveALPNProtocols()
	supportedVersions := profile.ResolveSupportedVersions()
	keyShares := toUTLSKeyShares(profile.ResolveKeyShareGroups())
	pskModes := toUint8Slice(profile.ResolvePSKModes())

	extensions := buildExtensions(profile, curves, pointFormats, sigAlgs, alpn, supportedVersions, keyShares, pskModes)

	return &utls.ClientHelloSpec{
		CipherSuites:       cipherSuites,
		CompressionMethods: []uint8{0}, // null compression only
		Extensions:         extensions,
		TLSVersMax:         utls.VersionTLS13,
		TLSVersMin:         utls.VersionTLS10,
	}
}

func buildExtensions(
	profile *Profile,
	curves []utls.CurveID,
	pointFormats []uint8,
	sigAlgs []utls.SignatureScheme,
	alpn []string,
	supportedVersions []uint16,
	keyShares []utls.KeyShare,
	pskModes []uint8,
) []utls.TLSExtension {
	var extOrder []uint16
	if profile != nil && len(profile.Extensions) > 0 {
		extOrder = profile.Extensions
	} else {
		extOrder = DefaultExtensionOrder
	}

	extensions := make([]utls.TLSExtension, 0, len(extOrder)+2)

	for _, id := range extOrder {
		if IsGREASEValue(id) {
			extensions = append(extensions, &utls.UtlsGREASEExtension{})
			continue
		}
		ext := buildExtensionByID(id, curves, pointFormats, sigAlgs, alpn, supportedVersions, keyShares, pskModes)
		if ext != nil {
			extensions = append(extensions, ext)
		}
	}

	enableGREASE := profile != nil && profile.EnableGREASE
	usingDefaultOrder := profile == nil || len(profile.Extensions) == 0
	if enableGREASE && usingDefaultOrder {
		extensions = append([]utls.TLSExtension{&utls.UtlsGREASEExtension{}}, extensions...)
		extensions = append(extensions, &utls.UtlsGREASEExtension{})
	}

	return extensions
}

func buildExtensionByID(
	id uint16,
	curves []utls.CurveID,
	pointFormats []uint8,
	sigAlgs []utls.SignatureScheme,
	alpn []string,
	supportedVersions []uint16,
	keyShares []utls.KeyShare,
	pskModes []uint8,
) utls.TLSExtension {
	switch id {
	case 0: // server_name
		return &utls.SNIExtension{}
	case 5: // status_request (OCSP)
		return &utls.StatusRequestExtension{}
	case 10: // supported_groups
		return &utls.SupportedCurvesExtension{Curves: curves}
	case 11: // ec_point_formats
		return &utls.SupportedPointsExtension{SupportedPoints: pointFormats}
	case 13: // signature_algorithms
		return &utls.SignatureAlgorithmsExtension{SupportedSignatureAlgorithms: sigAlgs}
	case 16: // ALPN
		return &utls.ALPNExtension{AlpnProtocols: alpn}
	case 18: // signed_certificate_timestamp
		return &utls.SCTExtension{}
	case 23: // extended_master_secret
		return &utls.ExtendedMasterSecretExtension{}
	case 35: // session_ticket
		return &utls.SessionTicketExtension{}
	case 43: // supported_versions
		return &utls.SupportedVersionsExtension{Versions: supportedVersions}
	case 45: // psk_key_exchange_modes
		return &utls.PSKKeyExchangeModesExtension{Modes: pskModes}
	case 50: // signature_algorithms_cert
		return &utls.SignatureAlgorithmsCertExtension{SupportedSignatureAlgorithms: sigAlgs}
	case 51: // key_share
		return &utls.KeyShareExtension{KeyShares: keyShares}
	case 0xfe0d: // encrypted_client_hello (ECH GREASE, 65037)
		return &utls.GREASEEncryptedClientHelloExtension{}
	case 0xff01: // renegotiation_info (65281)
		return &utls.RenegotiationInfoExtension{Renegotiation: utls.RenegotiateOnceAsClient}
	default:
		return &utls.GenericExtension{Id: id}
	}
}

// ========== 类型转换 ==========

func toUTLSCurves(raw []uint16) []utls.CurveID {
	out := make([]utls.CurveID, len(raw))
	for i, v := range raw {
		out[i] = utls.CurveID(v)
	}
	return out
}

func toUTLSSigAlgs(raw []uint16) []utls.SignatureScheme {
	out := make([]utls.SignatureScheme, len(raw))
	for i, v := range raw {
		out[i] = utls.SignatureScheme(v)
	}
	return out
}

func toUTLSKeyShares(raw []uint16) []utls.KeyShare {
	out := make([]utls.KeyShare, len(raw))
	for i, g := range raw {
		out[i] = utls.KeyShare{Group: utls.CurveID(g)}
	}
	return out
}

func toUint8Slice(raw []uint16) []uint8 {
	out := make([]uint8, len(raw))
	for i, v := range raw {
		out[i] = uint8(v)
	}
	return out
}
