package jwt

import (
	"testing"

	"server_go/config"
)

func TestGenerateTokenCarriesSessionID(t *testing.T) {
	Init("test-secret-not-for-production")
	config.C.App.TokenPeriod = 3600

	token, err := GenerateToken(7, 3, "session-123", 5)
	if err != nil {
		t.Fatalf("generate token: %v", err)
	}

	claims, err := ParseToken(token)
	if err != nil {
		t.Fatalf("parse token: %v", err)
	}
	if claims.UserID != 7 || claims.PV != 3 || claims.SID != "session-123" || claims.TenantID != 5 {
		t.Fatalf("unexpected claims: %#v", claims)
	}
}

// 空密钥必须 panic：禁止回退到任何硬编码默认值（否则用公开已知密钥签发 token）
func TestInitEmptySecretPanics(t *testing.T) {
	defer func() {
		if r := recover(); r == nil {
			t.Fatal("Init(\"\") 应当 panic，但没有")
		}
	}()
	Init("")
}
