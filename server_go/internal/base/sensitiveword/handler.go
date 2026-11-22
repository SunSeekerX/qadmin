package sensitiveword

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/middleware"
	"server_go/pkg/response"
)

// Handler 敏感词控制器，对齐 NestJS SensitiveWordController（/system/sensitive-word）
type Handler struct{ Svc *SensitiveWordService }

func NewHandler(svc *SensitiveWordService) *Handler { return &Handler{Svc: svc} }

func (h *Handler) List(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	if pageNum < 1 {
		pageNum = 1
	}
	rows, total, err := h.Svc.List(c.Query("word"), c.Query("status"), (pageNum-1)*pageSize, pageSize)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

// Test 检测文本是否含敏感词（返回 valid/words/replaced）
func (h *Handler) Test(c *gin.Context) {
	var body TestReq
	if c.ShouldBindJSON(&body) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	words := h.Svc.Validate(body.Text)
	response.Ok(c, gin.H{
		"valid":    len(words) == 0,
		"words":    words,
		"replaced": h.Svc.Replace(body.Text, '*'),
	})
}

func (h *Handler) Get(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	w, err := h.Svc.FindByID(id)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, w)
}

func (h *Handler) Add(c *gin.Context) {
	var body WordBody
	if c.ShouldBindJSON(&body) != nil || body.Word == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if len([]rune(body.Word)) > 64 {
		response.ValidationFailed(c, "敏感词长度不能超过 64 个字符")
		return
	}
	if err := h.Svc.Add(body.Word, body.Status, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *Handler) Update(c *gin.Context) {
	var body WordBody
	if c.ShouldBindJSON(&body) != nil || body.ID == 0 {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.Update(body.ID, body.Word, body.Status, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) Delete(c *gin.Context) {
	var ids []int
	for _, p := range strings.Split(c.Param("ids"), ",") {
		if n, err := strconv.Atoi(strings.TrimSpace(p)); err == nil {
			ids = append(ids, n)
		}
	}
	if err := h.Svc.Delete(ids); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// RegisterRoutes 注册敏感词路由（auth 为已套 JWTAuth 的组）
func RegisterRoutes(auth *gin.RouterGroup, db *gorm.DB, perm func(string) gin.HandlerFunc) {
	h := NewHandler(NewSensitiveWordService(db))
	g := auth.Group("/system/sensitive-word")
	g.GET("/list", perm("system:sensitive-word:query"), h.List)
	g.POST("/test", h.Test)
	g.GET("/:id", perm("system:sensitive-word:query"), h.Get)
	g.POST("", perm("system:sensitive-word:add"), h.Add)
	g.PUT("", perm("system:sensitive-word:edit"), h.Update)
	g.DELETE("/:ids", perm("system:sensitive-word:remove"), h.Delete)
}
