package apilog

import (
	"strconv"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/pkg/response"
)

// Handler API 日志控制器，对齐 NestJS ApiLogController（/infra/api-log）
type Handler struct{ Svc *ApiLogService }

func NewHandler(svc *ApiLogService) *Handler { return &Handler{Svc: svc} }

func page(c *gin.Context) (int, int) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	if pageNum < 1 {
		pageNum = 1
	}
	return (pageNum - 1) * pageSize, pageSize
}

func (h *Handler) AccessList(c *gin.Context) {
	skip, take := page(c)
	userID, _ := strconv.Atoi(c.Query("userId"))
	rows, total, err := h.Svc.AccessList(c.Query("requestUrl"), userID, c.Query("beginTime"), c.Query("endTime"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) ErrorList(c *gin.Context) {
	skip, take := page(c)
	rows, total, err := h.Svc.ErrorList(c.Query("requestUrl"), c.Query("processStatus"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) Process(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	if err := h.Svc.UpdateErrorProcess(id, c.Query("status")); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) CleanAccess(c *gin.Context) {
	if err := h.Svc.CleanAccess(); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// RegisterRoutes 注册 API 日志路由（auth 为已套 JWTAuth 的组）。
// 返回 service 供调用方挂载记录中间件。
func RegisterRoutes(auth *gin.RouterGroup, db *gorm.DB, perm func(string) gin.HandlerFunc) *ApiLogService {
	svc := NewApiLogService(db)
	RegisterRoutesWith(auth, svc, perm)
	return svc
}

// RegisterRoutesWith 用已有 service 注册路由（避免重复建 service）
func RegisterRoutesWith(auth *gin.RouterGroup, svc *ApiLogService, perm func(string) gin.HandlerFunc) {
	h := NewHandler(svc)
	g := auth.Group("/infra/api-log")
	g.GET("/access/list", perm("infra:api-access-log:query"), h.AccessList)
	g.GET("/error/list", perm("infra:api-error-log:query"), h.ErrorList)
	g.PUT("/error/:id/process", perm("infra:api-error-log:edit"), h.Process)
	g.DELETE("/access/clean", perm("infra:api-access-log:remove"), h.CleanAccess)
}
