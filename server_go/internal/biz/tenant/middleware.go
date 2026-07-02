package tenant

import (
	"strconv"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/middleware"
	"server_go/pkg/i18n"
	"server_go/pkg/response"
)

// Middleware 租户上下文中间件，对齐 NestJS TenantMiddleware。置于业务路由前。
// 多租户关闭：统一落系统租户 0 并忽略过滤；开启：从 header tenant-id 取号（缺失留待 Guard 回填）
func Middleware() gin.HandlerFunc {
	return func(c *gin.Context) {
		if !IsEnabled() {
			SetTenantID(c, SystemTenantID)
			SetIgnore(c, true)
			c.Next()
			return
		}
		if raw := c.GetHeader("tenant-id"); raw != "" {
			if parsed, err := strconv.Atoi(raw); err == nil {
				SetTenantID(c, parsed)
			}
		}
		c.Next()
	}
}

// SecurityGuard 租户安全 Guard，对齐 NestJS TenantSecurityGuard。放在 JWTAuth 之后。
// svc 用于校验租户合法；从 JWT claims 取 jwtTenantID（由 jwt_auth 中间件存入 context）
func SecurityGuard(svc *TenantService) gin.HandlerFunc {
	return func(c *gin.Context) {
		if !IsEnabled() {
			c.Next()
			return
		}
		jwtTenantID := middleware.GetTenantID(c) // jwt_auth 存入
		headerTenantID, hasHeader := GetTenantID(c)

		// 平台超管（系统租户 0）：可跨租户
		if jwtTenantID == 0 {
			if !hasHeader {
				SetTenantID(c, 0)
			} else if headerTenantID != 0 {
				if err := svc.ValidTenant(headerTenantID); err != nil {
					abortBiz(c, err)
					return
				}
			}
			c.Next()
			return
		}

		// 普通租户用户：header 缺失用 JWT 回填；不一致 → 越权
		if !hasHeader {
			SetTenantID(c, jwtTenantID)
		} else if headerTenantID != jwtTenantID {
			response.FailStatus(c, 403, 403, "无权访问该租户的数据")
			c.Abort()
			return
		}
		if err := svc.ValidTenant(jwtTenantID); err != nil {
			abortBiz(c, err)
			return
		}
		c.Next()
	}
}

// PlatformAdminGuard 平台超管 Guard，对齐 NestJS PlatformAdminGuard。
// 仅系统租户（jwtTenantID=0）可访问租户/套餐管理接口
func PlatformAdminGuard() gin.HandlerFunc {
	return func(c *gin.Context) {
		if middleware.GetTenantID(c) != 0 {
			response.FailStatus(c, 403, 403, "仅平台超级管理员可操作")
			c.Abort()
			return
		}
		c.Next()
	}
}

// TenantIgnore 标记本请求忽略租户过滤（@TenantIgnore），用于 tenant/package 自身管理接口
func TenantIgnore() gin.HandlerFunc {
	return func(c *gin.Context) {
		SetIgnore(c, true)
		c.Next()
	}
}

// abortBiz 把 i18n 业务错误渲染进信封并中断
func abortBiz(c *gin.Context, err error) {
	lang := middleware.GetLang(c)
	if be, ok := i18n.AsBizError(err); ok {
		response.FailBiz(c, lang, be)
	} else {
		response.FailStatus(c, 403, 403, err.Error())
	}
	c.Abort()
}
