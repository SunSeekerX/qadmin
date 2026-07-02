package jwt

import (
	"errors"
	"time"

	gojwt "github.com/golang-jwt/jwt/v5"

	"server_go/config"
)

// Claims 与 NestJS JWT payload 兼容
// NestJS payload: { userId, pv, sid, tenantId }
type Claims struct {
	UserID   int    `json:"userId"`
	PV       int    `json:"pv"` // password version
	SID      string `json:"sid,omitempty"`
	TenantID int    `json:"tenantId"`       // 多租户：所属租户编号（0=系统租户/平台超管）
	Type     string `json:"type,omitempty"` // 非空时表示非管理员 token
	gojwt.RegisteredClaims
}

var jwtSecret []byte

// Init 注入 JWT 签名密钥。
// 空密钥直接 panic：禁止回退到任何硬编码默认值，否则会用公开已知密钥签发/校验 token（鉴权被绕过）。
func Init(secret string) {
	if secret == "" {
		panic("jwt_secret 未配置：必须在 config.<env>.yaml 的 app.jwt_secret 设置非空随机密钥")
	}
	jwtSecret = []byte(secret)
}

func GenerateToken(userID, pv int, sessionID string, tenantID int) (string, error) {
	claims := Claims{
		UserID:   userID,
		PV:       pv,
		SID:      sessionID,
		TenantID: tenantID,
		RegisteredClaims: gojwt.RegisteredClaims{
			ExpiresAt: gojwt.NewNumericDate(time.Now().Add(time.Duration(config.C.App.TokenPeriod) * time.Second)),
			IssuedAt:  gojwt.NewNumericDate(time.Now()),
		},
	}
	token := gojwt.NewWithClaims(gojwt.SigningMethodHS256, claims)
	return token.SignedString(jwtSecret)
}

func ParseToken(tokenStr string) (*Claims, error) {
	token, err := gojwt.ParseWithClaims(tokenStr, &Claims{}, func(t *gojwt.Token) (interface{}, error) {
		return jwtSecret, nil
	})
	if err != nil {
		return nil, err
	}
	if claims, ok := token.Claims.(*Claims); ok && token.Valid {
		return claims, nil
	}
	return nil, gojwt.ErrTokenInvalidClaims
}

// ParseTokenIgnoreExpiry 解析 token 但容忍纯过期错误（用于 logout 清除已过期 token 的服务端状态）
// 仅当错误集合里只有 ErrTokenExpired 时放行，混合了 nbf/iat/签名等其他错误时仍拒绝
func ParseTokenIgnoreExpiry(tokenStr string) (*Claims, error) {
	token, err := gojwt.ParseWithClaims(tokenStr, &Claims{}, func(t *gojwt.Token) (interface{}, error) {
		return jwtSecret, nil
	})
	if err != nil {
		if !errors.Is(err, gojwt.ErrTokenExpired) {
			return nil, err
		}
		// 确认没有混入其他 claims/签名错误
		if errors.Is(err, gojwt.ErrTokenNotValidYet) ||
			errors.Is(err, gojwt.ErrTokenUsedBeforeIssued) ||
			errors.Is(err, gojwt.ErrTokenMalformed) ||
			errors.Is(err, gojwt.ErrTokenSignatureInvalid) ||
			errors.Is(err, gojwt.ErrTokenUnverifiable) {
			return nil, err
		}
	}
	if claims, ok := token.Claims.(*Claims); ok {
		return claims, nil
	}
	return nil, gojwt.ErrTokenInvalidClaims
}
