package middleware

import (
	"context"
	"encoding/json"
	"fmt"
	"net/http"

	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	"golang.org/x/sync/singleflight"

	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
)

// ReloadPermissionsFn 权限缓存重建回调，由 routes.go 注入 authSvc.ReloadPermissionCache
// 对齐 NestJS RolePermissionAuthGuard: 缓存缺失时从 DB 重新加载而非直接 401
var ReloadPermissionsFn func(userID int) error

var reloadGroup singleflight.Group
var middlewareLog = logger.Named("AuthMiddleware")

// getWithReload 从 Redis 读 key，缓存缺失时通过 singleflight 去重调用 ReloadPermissionsFn 重建后重试
func getWithReload(ctx context.Context, key string, uid int) (string, error) {
	val, err := rds.Client.Get(ctx, key).Result()
	if err != redis.Nil {
		return val, err
	}
	// 缓存缺失：必须有 ReloadPermissionsFn 才能继续
	if ReloadPermissionsFn == nil {
		return "", fmt.Errorf("permission cache missing and reload function not registered")
	}
	_, reloadErr, _ := reloadGroup.Do(fmt.Sprintf("reload:%d", uid), func() (interface{}, error) {
		return nil, ReloadPermissionsFn(uid)
	})
	if reloadErr != nil {
		middlewareLog.Warnf("reload permissions failed uid=%d: %v", uid, reloadErr)
		return "", reloadErr
	}
	return rds.Client.Get(ctx, key).Result()
}

// Public 标记路由为公开（跳过 JWT 验证）
func Public() gin.HandlerFunc {
	return func(c *gin.Context) {
		c.Set("public", true)
		c.Next()
	}
}

// RequiresRoles 声明 + 校验角色（合一，不再依赖全局 RoleAuth）
func RequiresRoles(roles []string, logical string) gin.HandlerFunc {
	return func(c *gin.Context) {
		if logical == "" {
			logical = "OR"
		}
		userID, _ := c.Get(CtxUserID)
		uid, _ := userID.(int)
		ctx := context.Background()
		rolesJSON, err := getWithReload(ctx, rediskey.AdminRoleKeys(uid), uid)
		if err != nil && err != redis.Nil {
			c.AbortWithStatusJSON(http.StatusUnauthorized, map[string]interface{}{
				"code": 401, "msg": "登录状态已过期",
			})
			return
		}
		var userRoles []string
		if rolesJSON != "" {
			if err := json.Unmarshal([]byte(rolesJSON), &userRoles); err != nil {
				c.AbortWithStatusJSON(http.StatusUnauthorized, map[string]interface{}{
					"code": 401, "msg": "登录状态已过期",
				})
				return
			}
		}

		// admin 角色自动通过
		for _, r := range userRoles {
			if r == "admin" {
				c.Next()
				return
			}
		}
		// *:*:* 超权也放行（god-mode 对角色校验一致，对齐 NestJS guard）
		if permsJSON, perr := getWithReload(ctx, rediskey.AdminPermissions(uid), uid); perr == nil && permsJSON != "" {
			var userPerms []string
			if json.Unmarshal([]byte(permsJSON), &userPerms) == nil {
				for _, p := range userPerms {
					if p == "*:*:*" {
						c.Next()
						return
					}
				}
			}
		}
		if checkAccess(roles, userRoles, logical) {
			c.Next()
			return
		}
		c.AbortWithStatusJSON(http.StatusOK, map[string]interface{}{
			"code": 403, "msg": "没有权限访问",
		})
	}
}

// UserHasPermissions 复用 HTTP 权限缓存与回源逻辑,供已建立的长连接推送前重验。
func UserHasPermissions(ctx context.Context, userID int, perms []string, logical string) (bool, error) {
	permsJSON, err := getWithReload(ctx, rediskey.AdminPermissions(userID), userID)
	if err != nil && err != redis.Nil {
		return false, err
	}
	var owned []string
	if permsJSON != "" {
		if err := json.Unmarshal([]byte(permsJSON), &owned); err != nil {
			return false, err
		}
	}
	for _, permission := range owned {
		if permission == "*:*:*" {
			return true, nil
		}
	}
	return checkAccess(perms, owned, logical), nil
}

// RequiresPermissions 声明 + 校验权限（合一，不再依赖全局 PermissionAuth）
func RequiresPermissions(perms []string, logical string) gin.HandlerFunc {
	return func(c *gin.Context) {
		if logical == "" {
			logical = "OR"
		}
		userID, _ := c.Get(CtxUserID)
		uid, _ := userID.(int)
		allowed, err := UserHasPermissions(c.Request.Context(), uid, perms, logical)
		if err != nil {
			c.AbortWithStatusJSON(http.StatusUnauthorized, map[string]interface{}{
				"code": 401, "msg": "登录状态已过期",
			})
			return
		}
		if allowed {
			c.Next()
			return
		}
		c.AbortWithStatusJSON(http.StatusOK, map[string]interface{}{
			"code": 403, "msg": "没有权限访问",
		})
	}
}

// CORS 跨域中间件
var FrontendTelemetryCORS func(*gin.Context) bool

func CORS() gin.HandlerFunc {
	return func(c *gin.Context) {
		if FrontendTelemetryCORS != nil && FrontendTelemetryCORS(c) {
			return
		}
		c.Header("Access-Control-Allow-Origin", "*")
		c.Header("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS")
		c.Header("Access-Control-Allow-Headers", "Origin, Content-Type, Authorization")
		c.Header("Access-Control-Max-Age", "86400")
		if c.Request.Method == "OPTIONS" {
			c.AbortWithStatus(http.StatusNoContent)
			return
		}
		c.Next()
	}
}

// GetUserID 从 context 获取用户 ID
func GetUserID(c *gin.Context) int {
	v, _ := c.Get(CtxUserID)
	uid, _ := v.(int)
	return uid
}

// GetUserName 从 context 获取用户名
func GetUserName(c *gin.Context) string {
	v, _ := c.Get(CtxUserName)
	s, _ := v.(string)
	return s
}

// GetTenantID 从 context 获取 JWT 中的租户号（多租户；缺失或未启用时为 0）
func GetTenantID(c *gin.Context) int {
	v, _ := c.Get(CtxTenantID)
	id, _ := v.(int)
	return id
}

func checkAccess(required, owned []string, logical string) bool {
	ownedSet := make(map[string]bool, len(owned))
	for _, o := range owned {
		ownedSet[o] = true
	}

	if logical == "AND" {
		for _, r := range required {
			if !ownedSet[r] {
				return false
			}
		}
		return true
	}

	// OR
	for _, r := range required {
		if ownedSet[r] {
			return true
		}
	}
	return false
}
