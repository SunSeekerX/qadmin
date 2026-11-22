package tenant

import (
	"github.com/gin-gonic/gin"

	"server_go/internal/base/middleware"
)

// RegisterRoutes 注册租户/套餐管理路由，对齐 NestJS TenantController + TenantPackageController。
// 整组 @TenantIgnore（自身不隔离）+ PlatformAdminGuard（仅 tenantId=0）；simple-list 等公开。
// public: api 根组；auth: 已套 JWTAuth 的组；perm: 权限中间件工厂
func RegisterRoutes(public, auth *gin.RouterGroup, h *TenantHandler, svc *TenantService, perm func(string) gin.HandlerFunc) {
	// 公开：登录页下拉/定位（须在 :id 路由前）
	public.GET("/system/tenant/simple-list", middleware.Public(), h.SimpleList)
	public.GET("/system/tenant/get-id-by-website", middleware.Public(), h.GetIDByWebsite)
	public.GET("/system/tenant/get-id-by-name", middleware.Public(), h.GetIDByName)
	public.POST("/system/tenant/register", middleware.Public(), h.Register)

	// 租户管理：平台超管 + 忽略租户过滤
	t := auth.Group("/system/tenant", TenantIgnore(), PlatformAdminGuard())
	t.GET("/list", perm("system:tenant:query"), h.List)
	t.GET("/:id", perm("system:tenant:query"), h.Get)
	t.POST("", perm("system:tenant:add"), h.Add)
	t.PUT("", perm("system:tenant:edit"), h.Update)
	t.DELETE("/:ids", perm("system:tenant:remove"), h.Delete)

	// 套餐管理：平台超管 + 忽略租户过滤（权限字符复用 system:tenant:*）
	p := auth.Group("/system/tenant-package", TenantIgnore(), PlatformAdminGuard())
	p.GET("/enabled-list", h.PackageListEnabled)
	p.GET("/list", perm("system:tenant:query"), h.PackageList)
	p.GET("/:id", perm("system:tenant:query"), h.PackageGet)
	p.POST("", perm("system:tenant:add"), h.PackageAdd)
	p.PUT("", perm("system:tenant:edit"), h.PackageUpdate)
	p.DELETE("/:ids", perm("system:tenant:remove"), h.PackageDelete)
}
