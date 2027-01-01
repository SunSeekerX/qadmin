package tenant

import (
	"encoding/json"
	"errors"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/httputil"
	"server_go/internal/base/middleware"
	"server_go/pkg/response"
	"server_go/pkg/utils"
)

// OptionalString 区分 JSON 字段「未传」(Set=false)、「显式 null」(Set=true, Value=nil)、「字符串」(Set=true, Value!=nil)
type OptionalString struct {
	Set   bool
	Value *string
}

func (o *OptionalString) UnmarshalJSON(data []byte) error {
	o.Set = true
	if strings.TrimSpace(string(data)) == "null" {
		o.Value = nil
		return nil
	}
	var s string
	if err := json.Unmarshal(data, &s); err != nil {
		return err
	}
	o.Value = &s
	return nil
}

// TenantBody 租户新增/编辑请求
type TenantBody struct {
	TenantID      int            `json:"tenantId"`
	Name          string         `json:"name"`
	ContactName   string         `json:"contactName"`
	ContactMobile string         `json:"contactMobile"`
	Website       string         `json:"website"`
	Status        string         `json:"status"`
	PackageID     int            `json:"packageId"`
	ExpireTime    OptionalString `json:"expireTime"`
	AccountCount  int            `json:"accountCount"`
	Username      string         `json:"username"`
	Password      string         `json:"password"`
}

// PackageBody 套餐新增/编辑请求
type PackageBody struct {
	PackageID int    `json:"packageId"`
	Name      string `json:"name"`
	Status    string `json:"status"`
	MenuIDs   []int  `json:"menuIds"`
}

// TenantRegisterReq 租户注册请求
type TenantRegisterReq struct {
	Name          string `json:"name"`
	ContactName   string `json:"contactName"`
	ContactMobile string `json:"contactMobile"`
	Username      string `json:"username"`
	Password      string `json:"password"`
	Code          string `json:"code"`
	UUID          string `json:"uuid"`
}

// TenantHandler 租户管理控制器（薄壳），对齐 NestJS TenantController（/system/tenant）
type TenantHandler struct {
	Svc *TenantService
	Pkg *PackageService
}

func NewTenantHandler(svc *TenantService, pkg *PackageService) *TenantHandler {
	return &TenantHandler{Svc: svc, Pkg: pkg}
}

// ========== 公开接口 ==========

func (h *TenantHandler) SimpleList(c *gin.Context) {
	list, err := h.Svc.GetSimpleList()
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, list)
}

func (h *TenantHandler) GetIDByWebsite(c *gin.Context) {
	id, err := h.Svc.GetTenantIDByWebsite(c.Query("website"))
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, id)
}

func (h *TenantHandler) GetIDByName(c *gin.Context) {
	id, err := h.Svc.GetTenantIDByName(c.Query("name"))
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, id)
}

func (h *TenantHandler) Register(c *gin.Context) {
	var body TenantRegisterReq
	if c.ShouldBindJSON(&body) != nil || body.Name == "" || body.Username == "" || body.Password == "" || body.Code == "" || body.UUID == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if utf8.RuneCountInString(body.Name) > 30 {
		response.ValidationFailed(c, "租户名长度应为1-30")
		return
	}
	if utf8.RuneCountInString(body.Username) > 30 {
		response.ValidationFailed(c, "管理员账号长度应为1-30")
		return
	}
	tenantID, err := h.Svc.RegisterTenant(RegisterTenantInput{
		Name:          body.Name,
		ContactName:   body.ContactName,
		ContactMobile: body.ContactMobile,
		Username:      body.Username,
		Password:      body.Password,
		Code:          body.Code,
		UUID:          body.UUID,
	})
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, tenantID)
}

// ========== 平台超管接口 ==========

func (h *TenantHandler) List(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	if pageNum < 1 {
		pageNum = 1
	}
	rows, total, err := h.Svc.List(c.Query("name"), c.Query("status"), (pageNum-1)*pageSize, pageSize)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *TenantHandler) Get(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	t, err := h.Svc.FindByID(id)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, t)
}

func (h *TenantHandler) Add(c *gin.Context) {
	var body TenantBody
	if c.ShouldBindJSON(&body) != nil || body.Name == "" || body.Username == "" || body.Password == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if utf8.RuneCountInString(body.Name) > 30 {
		response.ValidationFailed(c, "租户名长度应为1-30")
		return
	}
	if utf8.RuneCountInString(body.Username) > 30 {
		response.ValidationFailed(c, "管理员账号长度应为1-30")
		return
	}
	_, expireTime, err := parseExpire(body.ExpireTime)
	if err != nil {
		response.ValidationFailed(c, err.Error())
		return
	}
	in := CreateTenantInput{
		Name: body.Name, ContactName: body.ContactName, ContactMobile: body.ContactMobile,
		Website: body.Website, Status: body.Status, PackageID: body.PackageID,
		ExpireTime: expireTime, AccountCount: body.AccountCount,
		Username: body.Username, Password: body.Password,
	}
	if _, err := h.Svc.CreateTenant(in, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *TenantHandler) Update(c *gin.Context) {
	var body TenantBody
	if c.ShouldBindJSON(&body) != nil || body.TenantID == 0 || body.Name == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if utf8.RuneCountInString(body.Name) > 30 {
		response.ValidationFailed(c, "租户名长度应为1-30")
		return
	}
	expireSet, expireTime, err := parseExpire(body.ExpireTime)
	if err != nil {
		response.ValidationFailed(c, err.Error())
		return
	}
	in := UpdateTenantInput{
		TenantID: body.TenantID, Name: body.Name, ContactName: body.ContactName,
		ContactMobile: body.ContactMobile, Website: body.Website, Status: body.Status,
		PackageID: body.PackageID, ExpireTimeSet: expireSet, ExpireTime: expireTime, AccountCount: body.AccountCount,
	}
	if err := h.Svc.UpdateTenant(in, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *TenantHandler) Delete(c *gin.Context) {
	ids := httputil.ParseIDs(c.Param("ids"))
	if err := h.Svc.DeleteTenant(ids, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// ========== 套餐接口 ==========

func (h *TenantHandler) PackageList(c *gin.Context) {
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	if pageNum < 1 {
		pageNum = 1
	}
	rows, total, err := h.Pkg.List(c.Query("name"), c.Query("status"), (pageNum-1)*pageSize, pageSize)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, rows, total)
}

func (h *TenantHandler) PackageListEnabled(c *gin.Context) {
	list, err := h.Pkg.ListEnabled()
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, list)
}

func (h *TenantHandler) PackageGet(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("id"))
	pkg, err := h.Pkg.FindByID(id)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, pkg)
}

func (h *TenantHandler) PackageAdd(c *gin.Context) {
	var body PackageBody
	if c.ShouldBindJSON(&body) != nil || body.Name == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Pkg.AddPackage(body.Name, body.Status, body.MenuIDs); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *TenantHandler) PackageUpdate(c *gin.Context) {
	var body PackageBody
	if c.ShouldBindJSON(&body) != nil || body.PackageID == 0 {
		response.ValidationFailed(c, "参数错误")
		return
	}
	err := h.Pkg.UpdatePackage(body.PackageID, body.Name, body.Status, body.MenuIDs, h.Svc.OnPackageMenuChange)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *TenantHandler) PackageDelete(c *gin.Context) {
	ids := httputil.ParseIDs(c.Param("ids"))
	err := h.Pkg.Delete(ids, middleware.GetUserName(c), h.Svc.CountByPackageID)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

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

// parseExpire 解析租户过期时间：
// - 未传：set=false, val=nil, err=nil（新增存 NULL，编辑保持原值）
// - 显式 null / 空串：set=true, val=nil, err=nil（新增存 NULL，编辑清空到期日）
// - 纯日期 YYYY-MM-DD：按业务时区当天 23:59:59 转 UTC
// - 带时区 RFC3339 / RFC3339Nano：转 UTC（截断到秒，对齐 MySQL datetime）
// - 无时区日期时间 YYYY-MM-DD HH:mm:ss / YYYY-MM-DDTHH:mm:ss：按业务时区转 UTC
// - 其他非法格式：返回校验错误
func parseExpire(opt OptionalString) (bool, *time.Time, error) {
	if !opt.Set {
		return false, nil, nil
	}
	if opt.Value == nil {
		return true, nil, nil
	}
	raw := strings.TrimSpace(*opt.Value)
	if raw == "" {
		return true, nil, nil
	}
	if len(raw) == 10 {
		if d, err := time.ParseInLocation(utils.TimeFormatDate, raw, utils.BizLoc); err == nil {
			utc := time.Date(d.Year(), d.Month(), d.Day(), 23, 59, 59, 0, utils.BizLoc).UTC()
			return true, &utc, nil
		}
		return false, nil, errors.New("过期时间格式不正确")
	}
	for _, layout := range []string{time.RFC3339, time.RFC3339Nano} {
		if t, err := time.Parse(layout, raw); err == nil {
			utc := t.UTC().Truncate(time.Second)
			return true, &utc, nil
		}
	}
	for _, layout := range []string{utils.TimeFormatDateTime, "2006-01-02T15:04:05"} {
		if t, err := time.ParseInLocation(layout, raw, utils.BizLoc); err == nil {
			utc := t.UTC()
			return true, &utc, nil
		}
	}
	return false, nil, errors.New("过期时间格式不正确")
}
