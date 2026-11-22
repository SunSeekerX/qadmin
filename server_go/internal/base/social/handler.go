package social

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/middleware"
	"server_go/internal/base/social/model"
	"server_go/pkg/i18n"
	"server_go/pkg/response"
)

// TokenIssuer 社交登录成功后签发 token 的能力（由 base 注入 AuthService.IssueTokenForUser）
type TokenIssuer func(userID int, ip, userAgent string) (string, error)

// Handler 社交登录控制器，对齐 NestJS SocialController（/system/social）
type Handler struct {
	Svc   *SocialService
	Issue TokenIssuer
}

func NewHandler(svc *SocialService, issue TokenIssuer) *Handler {
	return &Handler{Svc: svc, Issue: issue}
}

func page(c *gin.Context) (int, int) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	if pageNum < 1 {
		pageNum = 1
	}
	return (pageNum - 1) * pageSize, pageSize
}

func parseIDs(raw string) []int {
	var out []int
	for _, p := range strings.Split(raw, ",") {
		if n, err := strconv.Atoi(strings.TrimSpace(p)); err == nil {
			out = append(out, n)
		}
	}
	return out
}

// ========== 公开 ==========

func (h *Handler) AuthorizeURL(c *gin.Context) {
	u, err := h.Svc.BuildAuthorizeURL(c.Query("type"), c.Query("redirectUri"), c.Query("state"))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, u)
}

func (h *Handler) Login(c *gin.Context) {
	var body SocialLoginReq
	if c.ShouldBindJSON(&body) != nil || body.Type == "" || body.Code == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	userID, err := h.Svc.ResolveLoginUser(body.Type, body.Code, body.RedirectURI)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	if userID == 0 {
		response.Ok(c, gin.H{"bound": false})
		return
	}
	token, err := h.Issue(userID, c.ClientIP(), c.Request.UserAgent())
	if err != nil {
		// 租户失效等业务错误：保留 errCode 语义码（对齐 i18n 错误码契约），降级才用普通 Fail
		if be, ok := i18n.AsBizError(err); ok {
			response.FailBiz(c, middleware.GetLang(c), be)
			return
		}
		response.Fail(c, err.Error())
		return
	}
	response.Created(c, gin.H{"token": token})
}

// ========== 认证 ==========

func (h *Handler) Bind(c *gin.Context) {
	var body SocialBindReq
	if c.ShouldBindJSON(&body) != nil || body.Type == "" || body.Code == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.Bind(middleware.GetUserID(c), body.Type, body.Code, body.RedirectURI); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) Unbind(c *gin.Context) {
	if err := h.Svc.Unbind(middleware.GetUserID(c), c.Param("type")); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) MyBinds(c *gin.Context) {
	rows, err := h.Svc.MyBinds(middleware.GetUserID(c))
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, rows)
}

// ========== 客户端配置 ==========

func (h *Handler) ClientList(c *gin.Context) {
	skip, take := page(c)
	rows, total, err := h.Svc.ClientList(c.Query("name"), c.Query("status"), skip, take)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *Handler) ClientDetail(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	cli, err := h.Svc.FindClientByID(id)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, cli)
}

func (h *Handler) AddClient(c *gin.Context) {
	var cli model.SocialClient
	if c.ShouldBindJSON(&cli) != nil || cli.Type == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.AddClient(&cli, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *Handler) UpdateClient(c *gin.Context) {
	var cli model.SocialClient
	if c.ShouldBindJSON(&cli) != nil || cli.ID == 0 {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.UpdateClient(&cli, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *Handler) DeleteClient(c *gin.Context) {
	if err := h.Svc.DeleteClient(parseIDs(c.Param("ids"))); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// RegisterRoutes 注册社交登录路由。public 为 api 根组，auth 为已套 JWTAuth 的组，issue 为发 token 回调
func RegisterRoutes(public, auth *gin.RouterGroup, db *gorm.DB, perm func(string) gin.HandlerFunc, issue TokenIssuer) {
	h := NewHandler(NewSocialService(db), issue)
	// 公开
	public.GET("/system/social/authorize-url", middleware.Public(), h.AuthorizeURL)
	public.POST("/system/social/login", middleware.Public(), h.Login)
	// 认证
	g := auth.Group("/system/social")
	g.POST("/bind", h.Bind)
	g.DELETE("/unbind/:type", h.Unbind)
	g.GET("/my-binds", h.MyBinds)
	// 客户端（注意 client/:id 兜底放具体路由后）
	g.GET("/client/list", perm("system:social-client:query"), h.ClientList)
	g.POST("/client", perm("system:social-client:add"), h.AddClient)
	g.PUT("/client", perm("system:social-client:edit"), h.UpdateClient)
	g.DELETE("/client/:ids", perm("system:social-client:remove"), h.DeleteClient)
	g.GET("/client/:id", perm("system:social-client:query"), h.ClientDetail)
}
