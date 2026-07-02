package middleware

import (
	"context"
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"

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
func JWTAuth() gin.HandlerFunc {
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

		claims, err := jwt.ParseToken(tokenStr)
		if err != nil {
			response.Unauthorized(c, "登录状态已过期")
			return
		}

		// 验证 token 是否在 Redis 中
		ctx := context.Background()
		userID := claims.UserID

		// 先查多会话 Set，再查单会话 String（对齐 NestJS sys_auth.service.ts:78-87）
		isMember, err := rds.Client.SIsMember(ctx, rediskey.AdminTokens(userID), tokenStr).Result()
		if err != nil && err != redis.Nil {
			response.Unauthorized(c, "登录状态已过期")
			return
		}
		if !isMember {
			storedToken, err := rds.Client.Get(ctx, rediskey.AdminToken(userID)).Result()
			if err != nil && err != redis.Nil {
				response.Unauthorized(c, "登录状态已过期")
				return
			}
			if storedToken != tokenStr {
				response.Unauthorized(c, "登录状态已过期")
				return
			}
		}

		// 检查密码版本
		pvStr, err := rds.Client.Get(ctx, rediskey.AdminVersion(userID)).Result()
		if err != nil && err != redis.Nil {
			response.Unauthorized(c, "用户信息已被修改")
			return
		}
		if pvStr == "" {
			response.Unauthorized(c, "用户信息已被修改")
			return
		}
		pv, err := strconv.Atoi(pvStr)
		if err != nil || pv != claims.PV {
			response.Unauthorized(c, "用户信息已被修改")
			return
		}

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

func extractToken(c *gin.Context) string {
	auth := c.GetHeader("Authorization")
	if strings.HasPrefix(auth, "Bearer ") {
		return auth[7:]
	}
	return ""
}
