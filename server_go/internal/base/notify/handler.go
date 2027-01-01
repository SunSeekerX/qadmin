package notify

import (
	"strconv"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/httputil"
	"server_go/internal/base/middleware"
	"server_go/internal/base/notify/model"
	"server_go/pkg/response"
)

// SendTestReq 发送测试站内信请求
type SendTestReq struct {
	TemplateCode string         `json:"templateCode"`
	UserID       int            `json:"userId"`
	Params       map[string]any `json:"params"`
}

// ReadReq 标记已读请求
type ReadReq struct {
	IDs []int `json:"ids"`
}

// Handler 站内信控制器，对齐 NestJS NotifyController（/system/notify）
type Handler struct{ Svc *NotifyService }

func NewHandler(svc *NotifyService) *Handler { return &Handler{Svc: svc} }

// ========== 模板管理 ==========

func (h *Handler) TemplateList(c *gin.Context) {
	skip, take := httputil.Page(c)
	rows, total, err := h.Svc.TemplateList(c.Query("name"), c.Query("code"), c.Query("status"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) TemplateDetail(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	t, err := h.Svc.FindTemplateByID(id)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, t)
}

func (h *Handler) AddTemplate(c *gin.Context) {
	var t model.NotifyTemplate
	if c.ShouldBindJSON(&t) != nil || t.Code == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.AddTemplate(&t, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *Handler) UpdateTemplate(c *gin.Context) {
	var t model.NotifyTemplate
	if c.ShouldBindJSON(&t) != nil || t.ID == 0 {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.UpdateTemplate(&t, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) DeleteTemplate(c *gin.Context) {
	if err := h.Svc.DeleteTemplate(httputil.ParseIDs(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) SendTest(c *gin.Context) {
	var body SendTestReq
	if c.ShouldBindJSON(&body) != nil || body.TemplateCode == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.Send(body.TemplateCode, body.UserID, body.Params); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// ========== 我的消息 ==========

func (h *Handler) MyList(c *gin.Context) {
	skip, take := httputil.Page(c)
	rows, total, err := h.Svc.MyList(middleware.GetUserID(c), c.Query("readStatus"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) UnreadCount(c *gin.Context) {
	n, err := h.Svc.UnreadCount(middleware.GetUserID(c))
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, n)
}

func (h *Handler) Read(c *gin.Context) {
	var body ReadReq
	if c.ShouldBindJSON(&body) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.MarkRead(middleware.GetUserID(c), body.IDs); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) ReadAll(c *gin.Context) {
	if err := h.Svc.MarkAllRead(middleware.GetUserID(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) DeleteMessage(c *gin.Context) {
	if err := h.Svc.DeleteMessage(middleware.GetUserID(c), httputil.ParseIDs(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// RegisterRoutes 注册站内信路由（auth 为已套 JWTAuth 的组）
func RegisterRoutes(auth *gin.RouterGroup, svc *NotifyService, perm func(string) gin.HandlerFunc) {
	h := NewHandler(svc)
	g := auth.Group("/system/notify")
	// 模板（注意 template/:id 兜底放具体路由后）
	g.GET("/template/list", perm("system:notify-template:query"), h.TemplateList)
	g.POST("/template", perm("system:notify-template:add"), h.AddTemplate)
	g.PUT("/template", perm("system:notify-template:edit"), h.UpdateTemplate)
	g.DELETE("/template/:ids", perm("system:notify-template:remove"), h.DeleteTemplate)
	g.GET("/template/:id", perm("system:notify-template:query"), h.TemplateDetail)
	g.POST("/send-test", perm("system:notify-template:edit"), h.SendTest)
	// 我的消息（无特定权限，仅登录）
	g.GET("/message/my-list", h.MyList)
	g.GET("/message/unread-count", h.UnreadCount)
	g.PUT("/message/read", h.Read)
	g.PUT("/message/read-all", h.ReadAll)
	g.DELETE("/message/:ids", h.DeleteMessage)
}
