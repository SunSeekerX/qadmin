package mail

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/mail/model"
	"server_go/internal/base/middleware"
	"server_go/pkg/response"
)

// Handler 邮件控制器，对齐 NestJS MailController（/system/mail）
type Handler struct{ Svc *MailService }

func NewHandler(svc *MailService) *Handler { return &Handler{Svc: svc} }

func page(c *gin.Context) (int, int) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	if pageNum < 1 {
		pageNum = 1
	}
	return (pageNum - 1) * pageSize, pageSize
}

func ids(raw string) []int {
	var out []int
	for _, p := range strings.Split(raw, ",") {
		if n, err := strconv.Atoi(strings.TrimSpace(p)); err == nil {
			out = append(out, n)
		}
	}
	return out
}

// ========== 账号 ==========

func (h *Handler) AccountList(c *gin.Context) {
	skip, take := page(c)
	rows, total, err := h.Svc.AccountList(c.Query("mail"), c.Query("status"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) AccountEnabledList(c *gin.Context) {
	list, err := h.Svc.AccountEnabledList()
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, list)
}

func (h *Handler) AccountDetail(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	a, err := h.Svc.FindAccountByID(id)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, a)
}

func (h *Handler) AddAccount(c *gin.Context) {
	var a model.MailAccount
	if c.ShouldBindJSON(&a) != nil || a.Mail == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.AddAccount(&a, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *Handler) UpdateAccount(c *gin.Context) {
	var a model.MailAccount
	if c.ShouldBindJSON(&a) != nil || a.ID == 0 {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.UpdateAccount(&a, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) DeleteAccount(c *gin.Context) {
	if err := h.Svc.DeleteAccount(ids(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// ========== 模板 ==========

func (h *Handler) TemplateList(c *gin.Context) {
	skip, take := page(c)
	rows, total, err := h.Svc.TemplateList(c.Query("code"), c.Query("status"), skip, take)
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
	var t model.MailTemplate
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
	var t model.MailTemplate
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
	if err := h.Svc.DeleteTemplate(ids(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// ========== 日志 / 发送 ==========

func (h *Handler) LogList(c *gin.Context) {
	skip, take := page(c)
	rows, total, err := h.Svc.LogList(c.Query("toMail"), c.Query("sendStatus"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) SendTest(c *gin.Context) {
	var body SendTestReq
	if c.ShouldBindJSON(&body) != nil || body.To == "" || body.TemplateCode == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	result, err := h.Svc.Send(body.To, body.TemplateCode, body.Params)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, result)
}

// RegisterRoutes 注册邮件路由（auth 为已套 JWTAuth 的组）
func RegisterRoutes(auth *gin.RouterGroup, db *gorm.DB, perm func(string) gin.HandlerFunc) {
	h := NewHandler(NewMailService(db))
	g := auth.Group("/system/mail")
	// 账号
	g.GET("/account/list", perm("system:mail-account:query"), h.AccountList)
	g.GET("/account/enabled-list", h.AccountEnabledList)
	g.GET("/account/:id", perm("system:mail-account:query"), h.AccountDetail)
	g.POST("/account", perm("system:mail-account:add"), h.AddAccount)
	g.PUT("/account", perm("system:mail-account:edit"), h.UpdateAccount)
	g.DELETE("/account/:ids", perm("system:mail-account:remove"), h.DeleteAccount)
	// 模板
	g.GET("/template/list", perm("system:mail-template:query"), h.TemplateList)
	g.GET("/template/:id", perm("system:mail-template:query"), h.TemplateDetail)
	g.POST("/template", perm("system:mail-template:add"), h.AddTemplate)
	g.PUT("/template", perm("system:mail-template:edit"), h.UpdateTemplate)
	g.DELETE("/template/:ids", perm("system:mail-template:remove"), h.DeleteTemplate)
	// 日志 / 发送
	g.GET("/log/list", perm("system:mail-log:query"), h.LogList)
	g.POST("/send-test", perm("system:mail-template:edit"), h.SendTest)
}
