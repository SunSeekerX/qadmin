package nav

import (
	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/middleware"
	"server_go/pkg/response"
)

// RegisterRoutes 注册导航管理路由，对齐 NestJS NavController（前缀 /nav）
// data 接口公开；写操作要 biz:nav:add/edit/remove 权限（对齐 NestJS @RequiresPermissions）
// public 为 api 根组（挂公开路由），auth 为已套 JWTAuth 的组
func RegisterRoutes(public *gin.RouterGroup, auth *gin.RouterGroup, db *gorm.DB) {
	h := NewNavHandler(NewNavService(db))
	perm := func(p string) gin.HandlerFunc { return middleware.RequiresPermissions([]string{p}, "OR") }

	// 公开：前端展示数据
	public.GET("/nav/data", middleware.Public(), h.GetNavData)

	nav := auth.Group("/nav")
	// 分类
	nav.GET("/categories", h.GetCategoriesPaging)
	nav.GET("/categories/:id", h.GetCategoryByID)
	nav.POST("/categories", perm("biz:nav:add"), h.CreateCategory)
	nav.PUT("/categories/:id", perm("biz:nav:edit"), h.UpdateCategory)
	nav.DELETE("/categories/:id", perm("biz:nav:remove"), h.DeleteCategory)
	nav.DELETE("/categories", perm("biz:nav:remove"), h.BulkDeleteCategories)
	// 网站（注意：/categories/:categoryId/websites 与 /categories/:id 不冲突，gin 按注册区分）
	nav.GET("/categories/:id/websites", h.GetWebsitesByCategory)
	nav.GET("/categories/:id/websites/paging", h.GetWebsitesByCategoryPaging)
	nav.GET("/websites", h.GetWebsites)
	nav.GET("/websites/:id", h.GetWebsiteByID)
	nav.POST("/websites", perm("biz:nav:add"), h.CreateWebsite)
	nav.PUT("/websites/:id", perm("biz:nav:edit"), h.UpdateWebsite)
	nav.DELETE("/websites/:id", perm("biz:nav:remove"), h.DeleteWebsite)
	nav.DELETE("/websites", perm("biz:nav:remove"), h.BulkDeleteWebsites)
	// 通用
	// 排序：兼容 NestJS 的 /:type/:id/sort，同时保留显式路由
	nav.PUT("/categories/:id/sort", perm("biz:nav:edit"), h.UpdateCategorySort)
	nav.PUT("/websites/:id/sort", perm("biz:nav:edit"), h.UpdateWebsiteSort)
	nav.PUT("/:type/:id/sort", perm("biz:nav:edit"), func(c *gin.Context) {
		switch c.Param("type") {
		case "categories":
			h.UpdateCategorySort(c)
		case "websites":
			h.UpdateWebsiteSort(c)
		default:
			response.ValidationFailed(c, "参数错误")
		}
	})
	nav.GET("/check-url", h.CheckURL)
	nav.GET("/favicon", h.GetFavicon)
}
