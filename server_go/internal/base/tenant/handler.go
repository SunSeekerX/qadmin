package tenant

import (
	"strconv"
	"strings"
	"time"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/middleware"
	"server_go/pkg/response"
)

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
	if c.ShouldBindJSON(&body) != nil || body.Name == "" {
		response.ValidationFailed(c, "参数错误")
		return
	}
	in := CreateTenantInput{
		Name: body.Name, ContactName: body.ContactName, ContactMobile: body.ContactMobile,
		Website: body.Website, Status: body.Status, PackageID: body.PackageID,
		ExpireTime: parseExpire(body.ExpireTime), AccountCount: body.AccountCount,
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
	if c.ShouldBindJSON(&body) != nil || body.TenantID == 0 {
		response.ValidationFailed(c, "参数错误")
		return
	}
	in := UpdateTenantInput{
		TenantID: body.TenantID, Name: body.Name, ContactName: body.ContactName,
		ContactMobile: body.ContactMobile, Website: body.Website, Status: body.Status,
		PackageID: body.PackageID, ExpireTime: parseExpire(body.ExpireTime), AccountCount: body.AccountCount,
	}
	if err := h.Svc.UpdateTenant(in, middleware.GetUserName(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *TenantHandler) Delete(c *gin.Context) {
	ids := parseIDs(c.Param("ids"))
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
	ids := parseIDs(c.Param("ids"))
	err := h.Pkg.Delete(ids, middleware.GetUserName(c), h.Svc.CountByPackageID)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// parseIDs 解析逗号分隔的 id 串
func parseIDs(raw string) []int {
	var ids []int
	for _, part := range strings.Split(raw, ",") {
		if n, err := strconv.Atoi(strings.TrimSpace(part)); err == nil {
			ids = append(ids, n)
		}
	}
	return ids
}

// parseExpire 解析过期时间字符串（业务时区时间 → UTC 由统一函数处理；空返回 nil）
func parseExpire(s *string) *time.Time {
	if s == nil || *s == "" {
		return nil
	}
	for _, layout := range []string{"2006-01-02 15:04:05", time.RFC3339, "2006-01-02T15:04:05"} {
		if t, err := time.Parse(layout, *s); err == nil {
			utc := t.UTC()
			return &utc
		}
	}
	return nil
}
