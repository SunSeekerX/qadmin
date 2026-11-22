package gen

import (
	"github.com/gin-gonic/gin"
	"gorm.io/gorm"
)

// RegisterRoutes 注册代码生成路由，对齐 NestJS GenController（/tool/gen）。
// auth 为已套 JWTAuth 的组；perm 为权限中间件工厂。注意 :tableId 兜底路由须放在具体路由之后。
func RegisterRoutes(auth *gin.RouterGroup, db *gorm.DB, perm func(string) gin.HandlerFunc) {
	h := NewGenHandler(NewGenService(db))
	g := auth.Group("/tool/gen")
	g.GET("/list", perm("tool:gen:list"), h.List)
	g.GET("/db/list", perm("tool:gen:list"), h.DbList)
	g.GET("/preview/:tableId", perm("tool:gen:preview"), h.Preview)
	g.GET("/genCode/:tableName", perm("tool:gen:code"), h.GenCode)
	g.GET("/synchDb/:tableName", perm("tool:gen:edit"), h.SynchDb)
	g.GET("/batchGenCode", perm("tool:gen:code"), h.BatchGenCode)
	g.POST("/importTable", perm("tool:gen:import"), h.ImportTable)
	g.PUT("", perm("tool:gen:edit"), h.Update)
	g.DELETE("/:tableIds", perm("tool:gen:remove"), h.Delete)
	// 兜底详情路由放最后，避免吞掉 list/db 等
	g.GET("/:tableId", perm("tool:gen:query"), h.GetInfo)
}
