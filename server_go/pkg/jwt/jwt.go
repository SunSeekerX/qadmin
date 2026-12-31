package jwt

import (
	"errors"
	"time"

	gojwt "github.com/golang-jwt/jwt/v5"

	"server_go/config"
)

// Claims 与 NestJS JWT payload 兼容
type Claims struct {
	UserID   int    `json:"userId"`
	PV       int    `json:"pv"` // password version
	SID      string `json:"sid,omitempty"`
	SAT      int64  `json:"sat,omitempty"`  // 首次登录时间（秒）
	Idle     int64  `json:"idle,omitempty"` // 空闲窗口（秒），旧会话不滑动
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
	now := time.Now()
	idle, maximum := config.C.App.AdminSessionLimits()
	claims := Claims{
		UserID:   userID,
		PV:       pv,
		SID:      sessionID,
		SAT:      now.Unix(),
		Idle:     idle,
		TenantID: tenantID,
		RegisteredClaims: gojwt.RegisteredClaims{
			ExpiresAt: gojwt.NewNumericDate(now.Add(time.Duration(maximum) * time.Second)),
			IssuedAt:  gojwt.NewNumericDate(now),
		},
	}
	token := gojwt.NewWithClaims(gojwt.SigningMethodHS256, claims)
	return token.SignedString(jwtSecret)
}

// SlideTarget 只在消耗一个步长后延长，硬截止前绝不越过 exp。
func (c *Claims) SlideTarget(ttl, now int64) (int64, bool) {
	if ttl <= 0 || c.Idle <= 0 || c.ExpiresAt == nil {
		return 0, false
	}
	step := min(3600, max(30, c.Idle/24))
	if c.Idle <= 60 {
		step = max(1, c.Idle/4)
	}
	target := min(c.Idle, c.ExpiresAt.Unix()-now)
	return target, target > ttl && ttl <= c.Idle-step
}

func (c *Claims) StreamTouchInterval() time.Duration {
	if c.Idle <= 0 {
		return 15 * time.Minute
	}
	return time.Duration(min(900, max(15, c.Idle/3))) * time.Second
}

func ParseToken(tokenStr string) (*Claims, error) {
	token, err := gojwt.ParseWithClaims(tokenStr, &Claims{}, func(t *gojwt.Token) (interface{}, error) {
		return jwtSecret, nil
	}, gojwt.WithValidMethods([]string{gojwt.SigningMethodHS256.Alg()}))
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
	}, gojwt.WithValidMethods([]string{gojwt.SigningMethodHS256.Alg()}))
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
