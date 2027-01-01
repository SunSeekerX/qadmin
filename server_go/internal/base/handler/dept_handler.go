package handler

import (
	"strconv"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/dto"
	"server_go/internal/base/middleware"
	svc "server_go/internal/base/service"
	"server_go/internal/base/tenant"
	"server_go/pkg/response"
)

const (
	typeIDParam         = "typeId"
	typeIDsParam        = "typeIds"
	dictDatasParam      = "dictDatas"
	configIDsParam      = "configIds"
	postIDsParam        = "postIds"
	noticeIDsParam      = "noticeIds"
	legacyDictIDParam   = "dictId"
	legacyDictCodeParam = "dictCode"
	legacyConfigIDParam = "configId"
	legacyPostIDParam   = "postId"
	legacyNoticeIDParam = "noticeId"
)

func getPathParam(c *gin.Context, keys ...string) string {
	for _, key := range keys {
		value := c.Param(key)
		if value != "" {
			return value
		}
	}
	return ""
}

// ========== DeptHandler ==========

type DeptHandler struct{ Svc *svc.DeptService }

func NewDeptHandler(s *svc.DeptService) *DeptHandler { return &DeptHandler{Svc: s} }

func (h *DeptHandler) List(c *gin.Context) {
	var tenantFilter *int
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		tenantFilter = &tid
	}
	list, err := h.Svc.List(c.Query("deptName"), c.Query("status"), tenantFilter)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	if list == nil {
		list = []map[string]interface{}{}
	}
	response.Ok(c, list)
}

func (h *DeptHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("deptId"))
	dept, err := h.Svc.GetByID(id, tenant.TenantFilter(c))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, dept)
}

func (h *DeptHandler) Create(c *gin.Context) {
	var req dto.CreateDeptReq
	if c.ShouldBindJSON(&req) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if req.DeptName == "" {
		response.ValidationFailed(c, "部门名称不能为空")
		return
	}
	if len(req.DeptName) > 30 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	operator := middleware.GetUserName(c)
	if err := h.Svc.AddOrUpdate(req.ParentId, 0, req.DeptName, req.Leader, req.Phone, req.Email, req.Status, operator, operator, req.OrderNum, tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

func (h *DeptHandler) Update(c *gin.Context) {
	var req dto.UpdateDeptReq
	if c.ShouldBindJSON(&req) != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.Svc.AddOrUpdate(req.ParentId, req.DeptId, req.DeptName, req.Leader, req.Phone, req.Email, req.Status, "", middleware.GetUserName(c), req.OrderNum, tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

func (h *DeptHandler) Delete(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("deptId"))
	tenantFilter := tenant.TenantFilter(c)
	childs, err := h.Svc.FindChildsByParentID(id, tenantFilter)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	if len(childs) != 0 {
		response.Fail(c, "该部门下还存在其他部门，无法删除")
		return
	}
	if err := h.Svc.Delete(id, middleware.GetUserName(c), tenantFilter); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// Treeselect GET /system/dept/treeselect
func (h *DeptHandler) Treeselect(c *gin.Context) {
	dataScope, _ := c.Get(middleware.CtxDataScope)
	dataScopeStr, _ := dataScope.(string)
	tree, err := h.Svc.DeptTreeselectFiltered(dataScopeStr, tenant.TenantFilter(c))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	if tree == nil {
		tree = []*svc.TreeNode{}
	}
	response.Ok(c, tree)
}

// ListExclude GET /system/dept/list/exclude/:deptId
func (h *DeptHandler) ListExclude(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("deptId"))
	depts, err := h.Svc.ListExclude(id, tenant.TenantFilter(c))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, depts)
}

// DeptTreeByRole GET /system/role/deptTree/:roleId (注册在 role 路由组下)
func (h *DeptHandler) DeptTreeByRole(c *gin.Context) {
	roleID, _ := strconv.Atoi(c.Param("roleId"))
	data, err := h.Svc.DeptTreeByRoleID(roleID, tenant.TenantFilter(c))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c, data)
}

