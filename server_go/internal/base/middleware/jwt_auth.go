package middleware

import (
	"context"
	"fmt"
	"strconv"
	"strings"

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
		claims, err := ValidateSession(ctx, db, tokenStr)
		if err != nil {
			response.Unauthorized(c, "登录状态已过期")
			return
		}

		userID := claims.UserID

		// 从 Redis 加载用户信息到 context
		userName, err := rds.Client.Get(ctx, rediskey.AdminName(userID)).Result()
		if err != nil && err != redis.Nil {
			response.Unauthorized(c, "用户信息已被修改")
			return
		}
		nickName, err := rds.Client.Get(ctx, rediskey.AdminNickName(userID)).Result()
		if err != nil && err != redis.Nil {
			response.Unauthorized(c, "用户信息已被修改")
			return
		}
		deptID, err := rds.Client.Get(ctx, rediskey.AdminDeptID(userID)).Result()
		if err != nil && err != redis.Nil {
			response.Unauthorized(c, "用户信息已被修改")
			return
		}
		deptName, err := rds.Client.Get(ctx, rediskey.AdminDeptName(userID)).Result()
		if err != nil && err != redis.Nil {
			response.Unauthorized(c, "用户信息已被修改")
			return
		}

		c.Set(CtxUserID, userID)
		c.Set(CtxUserName, userName)
		c.Set(CtxNickName, nickName)
		c.Set(CtxDeptID, deptID)
		c.Set(CtxDeptName, deptName)
		c.Set(CtxTenantID, claims.TenantID)
		c.Set("token", tokenStr)

		c.Next()
	}
}

// ValidateSession 供 HTTP 和 WebSocket 共用，校验签名、会话撤销、密码版本及用户真实状态。
func ValidateSession(ctx context.Context, db *gorm.DB, tokenStr string) (*jwt.Claims, error) {
	claims, err := jwt.ParseToken(tokenStr)
	if err != nil {
		return nil, err
	}
	if claims.Type != "" {
		return nil, fmt.Errorf("登录状态已过期")
	}
	uid := claims.UserID
	present, err := rds.Client.SIsMember(ctx, rediskey.AdminTokens(uid), tokenStr).Result()
	if err != nil {
		return nil, err
	}
	if !present {
		stored, err := rds.Client.Get(ctx, rediskey.AdminToken(uid)).Result()
		if err != nil || stored != tokenStr {
			return nil, fmt.Errorf("登录状态已过期")
		}
	}
	pv, err := rds.Client.Get(ctx, rediskey.AdminVersion(uid)).Result()
	if err != nil || pv != strconv.Itoa(claims.PV) {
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
	return claims, nil
}

func extractToken(c *gin.Context) string {
	auth := c.GetHeader("Authorization")
	if strings.HasPrefix(auth, "Bearer ") {
		return auth[7:]
	}
	return ""
}
