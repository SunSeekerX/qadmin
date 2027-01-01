package middleware

import (
	"context"
	"fmt"
	"strconv"
	"strings"
	"time"

	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	"gorm.io/gorm"

	"server_go/internal/base/rediskey"
	"server_go/pkg/jwt"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
)

const (
	CtxUserID   = "userId"
	CtxUserName = "userName"
	CtxNickName = "nickName"
	CtxDeptID   = "deptId"
	CtxDeptName = "deptName"
	CtxTenantID = "jwtTenantId" // JWT 中的租户号（多租户）
	CtxSession  = "adminSession"
)

// JWTAuth JWT 认证中间件
// 检查 Authorization: Bearer <token>
// 跳过标记为 public 的路由
func JWTAuth(db *gorm.DB) gin.HandlerFunc {
	return func(c *gin.Context) {
		// 检查是否为公开路由
		if c.GetBool("public") {
			c.Next()
			return
		}

		tokenStr := extractToken(c)
		if tokenStr == "" {
			response.Unauthorized(c, "登录状态已过期")
			return
		}

		ctx := c.Request.Context()
		claims, err := ValidateSession(ctx, db, tokenStr, true)
		if err != nil {
			response.Unauthorized(c, "登录状态已过期")
			return
		}

		userID := claims.UserID

		// 单次 Redis MGET 批量加载用户信息到 context（1 RTT，替代原先 4 次串行 GET）
		userName, nickName, deptID, deptName, err := loadAdminProfileFromRedis(ctx, rds.Client, userID)
		if err != nil {
			response.Unauthorized(c, "用户信息已被修改")
			return
		}

		c.Set(CtxUserID, userID)
		c.Set(CtxUserName, userName)
		c.Set(CtxNickName, nickName)
		c.Set(CtxDeptID, deptID)
		c.Set(CtxDeptName, deptName)
		c.Set(CtxTenantID, claims.TenantID)
		c.Set(CtxSession, claims)
		c.Set("token", tokenStr)

		c.Next()
	}
}

func loadAdminProfileFromRedis(ctx context.Context, client redis.Cmdable, userID int) (userName, nickName, deptID, deptName string, err error) {
	vals, err := client.MGet(
		ctx,
		rediskey.AdminName(userID),
		rediskey.AdminNickName(userID),
		rediskey.AdminDeptID(userID),
		rediskey.AdminDeptName(userID),
	).Result()
	if err != nil && err != redis.Nil {
		return "", "", "", "", err
	}
	if len(vals) > 0 {
		if s, ok := vals[0].(string); ok {
			userName = s
		}
	}
	if len(vals) > 1 {
		if s, ok := vals[1].(string); ok {
			nickName = s
		}
	}
	if len(vals) > 2 {
		if s, ok := vals[2].(string); ok {
			deptID = s
		}
	}
	if len(vals) > 3 {
		if s, ok := vals[3].(string); ok {
			deptName = s
		}
	}
	return userName, nickName, deptID, deptName, nil
}

type AdminSession struct {
	*jwt.Claims
	IdleExpireAt int64
}

// 在校验用户状态后再次核对凭据与密码版本，过期或被替换的键不能复活。
const slideAdminSession = `
if redis.call('GET', KEYS[1]) ~= ARGV[1] or redis.call('GET', KEYS[2]) ~= ARGV[2] then return -2 end
local cur = redis.call('TTL', KEYS[1])
local target = tonumber(ARGV[3])
if cur <= 0 or cur >= target then return cur end
redis.call('EXPIRE', KEYS[1], target)
redis.call('EXPIRE', KEYS[3], target)
for i = 4, #KEYS do
  local ttl = redis.call('TTL', KEYS[i])
  if ttl >= 0 and ttl < target then redis.call('EXPIRE', KEYS[i], target) end
end
return target`

// ValidateSession 供 HTTP、SSE 和 WebSocket 共用，逐帧验权与定期续期分开。
func ValidateSession(ctx context.Context, db *gorm.DB, tokenStr string, allowSlide bool) (*AdminSession, error) {
	claims, err := jwt.ParseToken(tokenStr)
	if err != nil {
		return nil, err
	}
	if claims.Type != "" || claims.ExpiresAt == nil {
		return nil, fmt.Errorf("登录状态已过期")
	}
	uid := claims.UserID
	key := rediskey.AdminToken(uid)
	versionKey := rediskey.AdminVersion(uid)
	pipe := rds.Client.Pipeline()
	single := pipe.Get(ctx, key)
	singleTTL := pipe.TTL(ctx, key)
	version := pipe.Get(ctx, versionKey)
	var device *redis.StringCmd
	var legacy *redis.BoolCmd
	var multiTTL *redis.DurationCmd
	if claims.Idle > 0 {
		deviceKey := rediskey.AdminSessionToken(uid, claims.SID)
		device = pipe.Get(ctx, deviceKey)
		multiTTL = pipe.TTL(ctx, deviceKey)
	} else {
		legacy = pipe.SIsMember(ctx, rediskey.AdminTokens(uid), tokenStr)
		multiTTL = pipe.TTL(ctx, rediskey.AdminTokens(uid))
	}
	if _, err := pipe.Exec(ctx); err != nil && err != redis.Nil {
		return nil, err
	}
	ttl := singleTTL.Val()
	switch {
	case single.Val() == tokenStr:
	case device != nil && device.Val() == tokenStr:
		key = rediskey.AdminSessionToken(uid, claims.SID)
		ttl = multiTTL.Val()
	case legacy != nil && legacy.Val():
		ttl = multiTTL.Val()
	default:
		return nil, fmt.Errorf("登录状态已过期")
	}
	if ttl == -2 {
		return nil, fmt.Errorf("登录状态已过期")
	}
	if version.Val() != strconv.Itoa(claims.PV) {
		return nil, fmt.Errorf("用户信息已被修改")
	}
	var user struct {
		TenantID int
		Status   string
		DelFlag  string
	}
	if err := db.WithContext(ctx).Table("sys_user").Select("tenant_id, status, del_flag").Where("user_id = ?", uid).Take(&user).Error; err != nil {
		return nil, err
	}
	if user.Status != "0" || user.DelFlag != "0" || user.TenantID != claims.TenantID {
		return nil, fmt.Errorf("用户信息已被修改")
	}
	now := time.Now()
	expireAt := claims.ExpiresAt.UnixMilli()
	if ttl >= 0 {
		seconds := int64(ttl / time.Second)
		if target, due := claims.SlideTarget(seconds, now.Unix()); allowSlide && due {
			keys := []string{key, versionKey, rediskey.AdminOnlineSession(uid, claims.SID),
				rediskey.AdminName(uid), rediskey.AdminNickName(uid), rediskey.AdminDeptID(uid), rediskey.AdminDeptName(uid),
				rediskey.AdminPermissions(uid), rediskey.AdminRoleKeys(uid), rediskey.AdminRoles(uid)}
			seconds, err = rds.Client.Eval(ctx, slideAdminSession, keys, tokenStr, claims.PV, target).Int64()
			if err != nil || seconds < 0 {
				return nil, fmt.Errorf("登录状态已过期")
			}
		}
		expireAt = min(expireAt, (now.Unix()+seconds)*1000)
	}
	return &AdminSession{Claims: claims, IdleExpireAt: expireAt}, nil
}

func extractToken(c *gin.Context) string {
	auth := c.GetHeader("Authorization")
	if strings.HasPrefix(auth, "Bearer ") {
		return auth[7:]
	}
	return ""
}
