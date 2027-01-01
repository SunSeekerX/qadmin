package handler

import (
	"context"
	"fmt"
	"math/rand"
	"strings"

	"github.com/gin-gonic/gin"
	"github.com/go-redis/redis/v8"
	"github.com/google/uuid"

	"server_go/internal/base/dto"
	"server_go/internal/base/middleware"
	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	svc "server_go/internal/base/service"
	"server_go/internal/base/tenant"
	"server_go/pkg/i18n"
	"server_go/pkg/jwt"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
)

type AuthHandler struct {
	AuthSvc   *svc.AuthService
	MenuSvc   *svc.MenuService
	TenantSvc *tenant.TenantService
}

func NewAuthHandler(authSvc *svc.AuthService, menuSvc *svc.MenuService) *AuthHandler {
	return &AuthHandler{AuthSvc: authSvc, MenuSvc: menuSvc}
}

// Login POST /login
func (h *AuthHandler) Login(c *gin.Context) {
	var req dto.LoginReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}

	// password: null 视为校验失败（JSON null → Go 空字符串，需自定义 Unmarshal 检测）
	if req.PasswordNull {
		response.ValidationFailed(c, "密码不能为空")
		return
	}

	// 兼容 username（NestJS 前端）和 userName（Go 旧客户端）
	name := req.Username
	if name == "" {
		name = req.UserName
	}
	if name == "" {
		response.Fail(c, "用户名不能为空")
		return
	}

	// 多租户开启时强制校验 tenant-id 存在且租户合法（存在/未停用/未过期），对齐 NestJS LocalStrategy
	var loginTenantID *int
	if tenant.IsEnabled() {
		tid, ok := tenant.GetTenantID(c)
		if !ok {
			response.FailBiz(c, middleware.GetLang(c), i18n.Biz("TENANT_MISSING", nil))
			return
		}
		tenantSvc := h.TenantSvc
		if tenantSvc == nil {
			tenantSvc = tenant.NewTenantService(h.AuthSvc.DB, nil)
		}
		if err := tenantSvc.ValidTenant(tid); err != nil {
			if be, ok := i18n.AsBizError(err); ok {
				response.FailBiz(c, middleware.GetLang(c), be)
			} else {
				response.Fail(c, err.Error())
			}
			return
		}
		loginTenantID = &tid
	}

	// 验证码校验（IP 前 3 次免验证，之后强制）
	ip := c.ClientIP()
	userAgent := c.GetHeader("User-Agent")
	failKey := rediskey.AdminLoginAttempts(ip)
	failCount, err := rds.Client.Get(context.Background(), failKey).Int()
	if err != nil && err != redis.Nil {
		response.Fail(c, "读取登录失败次数失败")
		return
	}
	if failCount >= 3 {
		if req.UUID == "" || req.Code == "" {
			response.Fail(c, "请输入验证码")
			return
		}
		captchaKey := rediskey.CaptchaImg(req.UUID)
		stored, err := rds.Client.Get(context.Background(), captchaKey).Result()
		if delErr := rds.Client.Del(context.Background(), captchaKey).Err(); delErr != nil {
			response.Fail(c, "清理验证码失败")
			return
		}
		if err != nil || strings.ToLower(stored) != strings.ToLower(req.Code) {
			response.Fail(c, "验证码错误或已过期")
			return
		}
	}

	// 复用前面已读的 failCount（中间无写操作，避免同请求重复查同一 Redis key）
	result, err := h.AuthSvc.Login(name, req.Password, ip, userAgent, failCount, loginTenantID)
	if err != nil {
		if incrErr := rds.Client.Incr(context.Background(), failKey).Err(); incrErr == nil {
			if expireErr := rds.Client.Expire(context.Background(), failKey, rediskey.TTLLoginAttempt).Err(); expireErr != nil {
				response.Fail(c, "更新登录失败次数失败")
				return
			}
		} else {
			response.Fail(c, "更新登录失败次数失败")
			return
		}
		h.AuthSvc.WriteLoginLog(name, ip, userAgent, "1", err.Error())
		if be, ok := i18n.AsBizError(err); ok {
			response.FailBiz(c, middleware.GetLang(c), be)
		} else {
			response.Fail(c, err.Error())
		}
		return
	}

	if err := rds.Client.Del(context.Background(), failKey).Err(); err != nil {
		response.Fail(c, "清理登录失败次数失败")
		return
	}
	response.Created(c, result)
}

// Register POST /register
func (h *AuthHandler) Register(c *gin.Context) {
	var req dto.RegisterReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	name := req.Username
	if name == "" {
		name = req.UserName
	}
	if name == "" {
		response.Fail(c, "用户名不能为空")
		return
	}
	user := basemodel.SysUser{
		UserName:    name,
		NickName:    req.NickName,
		Email:       req.Email,
		Phonenumber: req.Phonenumber,
		Password:    req.Password,
		Status:      "0",
		DelFlag:     "0",
	}
	if user.NickName == "" {
		user.NickName = name
	}
	if err := h.AuthSvc.Register(&user); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.OkMsg(c, "注册成功")
}

// Logout POST /logout（对齐 NestJS @Public(): 有 token 就清除，过期也清，没 token 也成功）
func (h *AuthHandler) Logout(c *gin.Context) {
	auth := c.GetHeader("Authorization")
	if auth != "" && strings.HasPrefix(auth, "Bearer ") {
		tokenStr := auth[7:]
		claims, err := jwt.ParseTokenIgnoreExpiry(tokenStr)
		if err == nil && claims.UserID > 0 {
			if err := h.AuthSvc.Logout(claims.UserID, claims.SID, tokenStr); err != nil {
				response.Fail(c, "退出登录失败")
				return
			}
		}
	}
	response.Created(c)
}

func (h *AuthHandler) SessionHeartbeat(c *gin.Context) {
	session := c.MustGet(middleware.CtxSession).(*middleware.AdminSession)
	response.Ok(c, gin.H{"idleExpireAt": session.IdleExpireAt, "maxExpireAt": session.ExpiresAt.UnixMilli()})
}

// GetInfo GET /getInfo
func (h *AuthHandler) GetInfo(c *gin.Context) {
	userID := middleware.GetUserID(c)
	info, err := h.AuthSvc.GetInfo(userID)
	if err != nil {
		response.Fail(c, "获取用户信息失败")
		return
	}
	response.Ok(c, info)
}

// CaptchaImage GET /captchaImage — 生成验证码
func (h *AuthHandler) CaptchaImage(c *gin.Context) {
	// 生成 4 位数字验证码
	code := fmt.Sprintf("%04d", rand.Intn(10000))
	id := uuid.New().String()

	// 存储到 Redis
	if err := rds.Client.Set(context.Background(), rediskey.CaptchaImg(id), code, rediskey.TTLCaptcha).Err(); err != nil {
		response.Fail(c, "生成验证码失败")
		return
	}

	// 返回验证码信息（前端用 uuid 和 img 展示）
	// 生成简单的 SVG 验证码图片
	svg := generateCaptchaSVG(code)

	response.Ok(c, map[string]interface{}{
		"uuid": id,
		"img":  svg,
	})
}

// generateCaptchaSVG 生成简单的 SVG 验证码
func generateCaptchaSVG(code string) string {
	var b strings.Builder
	b.WriteString(`<svg xmlns="http://www.w3.org/2000/svg" width="120" height="40">`)
	b.WriteString(`<rect width="120" height="40" fill="#f0f0f0"/>`)
	for i, ch := range code {
		x := 15 + i*25
		y := 25 + rand.Intn(10) - 5
		rotation := rand.Intn(30) - 15
		b.WriteString(fmt.Sprintf(
			`<text x="%d" y="%d" font-size="24" font-family="monospace" fill="#333" transform="rotate(%d %d %d)">%c</text>`,
			x, y, rotation, x, y, ch,
		))
	}
	// 干扰线
	for i := 0; i < 3; i++ {
		b.WriteString(fmt.Sprintf(
			`<line x1="%d" y1="%d" x2="%d" y2="%d" stroke="#ccc" stroke-width="1"/>`,
			rand.Intn(120), rand.Intn(40), rand.Intn(120), rand.Intn(40),
		))
	}
	b.WriteString(`</svg>`)
	return b.String()
}

// CheckCaptchaRequired GET /check-captcha-required — 前端登录页判断是否需要验证码
func (h *AuthHandler) CheckCaptchaRequired(c *gin.Context) {
	ip := c.ClientIP()
	failCount, err := rds.Client.Get(context.Background(), rediskey.AdminLoginAttempts(ip)).Int()
	if err != nil && err != redis.Nil {
		response.Fail(c, "读取登录失败次数失败")
		return
	}
	response.Ok(c, map[string]interface{}{
		"captchaRequired": failCount >= 3,
	})
}

// GetRouters GET /getRouters
func (h *AuthHandler) GetRouters(c *gin.Context) {
	userID := middleware.GetUserID(c)
	routers, err := h.MenuSvc.GetRoutersByUserID(userID)
	if err != nil {
		response.Fail(c, "获取路由失败")
		return
	}
	response.Ok(c, routers)
}
