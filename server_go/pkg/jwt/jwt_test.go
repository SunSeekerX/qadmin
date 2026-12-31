package jwt

import (
	"testing"
	"time"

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
	if claims.SAT != claims.IssuedAt.Unix() || claims.ExpiresAt.Unix() != claims.SAT+3600 || claims.Idle != 3600 {
		t.Fatalf("unexpected session limits: %#v", claims)
	}
}

func TestAdminSessionLimitsAndTouch(t *testing.T) {
	app := config.AppConfig{}
	if idle, maxAge := app.AdminSessionLimits(); idle != 604800 || maxAge != 2592000 {
		t.Fatalf("default limits: %d / %d", idle, maxAge)
	}
	app.TokenPeriod, app.AdminSessionMaxPeriod, app.AdminSessionIdlePeriod = 3600, 1800, 600
	prev := config.C.App
	config.C.App = app
	t.Cleanup(func() { config.C.App = prev })
	Init("test-secret-not-for-production")
	token, err := GenerateToken(1, 2, "device", 0)
	if err != nil {
		t.Fatal(err)
	}
	c, err := ParseToken(token)
	if err != nil {
		t.Fatal(err)
	}
	if c.StreamTouchInterval() != 200*time.Second || c.ExpiresAt.Unix()-c.SAT != 1800 {
		t.Fatalf("wrong stream interval or cap: %#v", c)
	}
	for _, tc := range []struct {
		ttl, elapsed, target int64
		slide                bool
	}{{599, 1, 600, false}, {570, 30, 600, true}, {90, 1700, 100, true}, {100, 1700, 100, false}, {0, 1700, 0, false}} {
		if target, slide := c.SlideTarget(tc.ttl, c.SAT+tc.elapsed); target != tc.target || slide != tc.slide {
			t.Fatalf("%+v: got %d, %v", tc, target, slide)
		}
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
