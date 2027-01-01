package isayhandler

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/middleware"
	isayservice "server_go/internal/biz/isay/service"
	"server_go/pkg/response"
)

// AddReq 新增 iSay 请求
type AddReq struct {
	Content string `json:"content"`
	Status  string `json:"status"`
}

// UpdateReq 编辑 iSay 请求
type UpdateReq struct {
	ID      int    `json:"id"`
	Content string `json:"content"`
	Status  string `json:"status"`
}

type IsayHandler struct {
	Svc *isayservice.IsayService
}

func NewIsayHandler(svc *isayservice.IsayService) *IsayHandler {
	return &IsayHandler{Svc: svc}
}

func (h *IsayHandler) RegisterRoutes(api, auth *gin.RouterGroup) {
	perm := func(p string) gin.HandlerFunc {
		return middleware.RequiresPermissions([]string{p}, "OR")
	}
	group := auth.Group("/isay")
	group.POST("", middleware.RepeatSubmit(5), perm("biz:isay:add"), h.Add)
	group.GET("/list", perm("biz:isay:query"), h.List)
	group.GET("/:id", perm("biz:isay:query"), h.GetOne)
	group.PUT("", middleware.RepeatSubmit(5), perm("biz:isay:edit"), h.Update)
	group.DELETE("/:ids", perm("biz:isay:remove"), h.Delete)

	pub := api.Group("/isay", middleware.Public())
	pub.GET("/public", h.PublicList)
}

func (h *IsayHandler) Add(c *gin.Context) {
	var req AddReq
	if err := c.ShouldBindJSON(&req); err != nil || req.Content == "" {
		response.ValidationFailed(c, "内容不能为空")
		return
	}
	if err := h.Svc.Add(req.Content, req.Status, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *IsayHandler) List(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "20"))
	rows, total, err := h.Svc.List(isayservice.ListOpts{
		PageNum:  pageNum,
		PageSize: pageSize,
		Status:   c.Query("status"),
		Keyword:  c.Query("keyword"),
	})
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.OkPage(c, rows, total)
}

func (h *IsayHandler) GetOne(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	row, err := h.Svc.FindByID(id)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, row)
}

func (h *IsayHandler) Update(c *gin.Context) {
	var req UpdateReq
	if err := c.ShouldBindJSON(&req); err != nil || req.ID == 0 || req.Content == "" {
		response.Fail(c, "参数校验失败")
		return
	}
	if err := h.Svc.Update(req.ID, req.Content, req.Status, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *IsayHandler) Delete(c *gin.Context) {
	ids := strings.Split(c.Param("ids"), ",")
	if len(ids) == 0 {
		response.Fail(c, "参数校验失败")
		return
	}
	if err := h.Svc.Delete(ids); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *IsayHandler) PublicList(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "20"))
	rows, total, err := h.Svc.PublicList(isayservice.ListOpts{
		PageNum:  pageNum,
		PageSize: pageSize,
		Keyword:  c.Query("keyword"),
	})
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.OkPage(c, rows, total)
}
