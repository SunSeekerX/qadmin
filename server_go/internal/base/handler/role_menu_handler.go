package handler

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/internal/base/dto"
	"server_go/internal/base/middleware"
	basemodel "server_go/internal/base/model"
	svc "server_go/internal/base/service"
	"server_go/internal/base/tenant"
	"server_go/pkg/response"
	"server_go/pkg/types"
)

// ========== RoleHandler ==========

type RoleHandler struct {
	RoleSvc *svc.RoleService
	// 租户套餐允许菜单查询（由 routes 注入 tenantSvc.GetTenantAllowedMenuIDs），用于角色菜单越权校验
	AllowedMenuIDsFn func(tenantID int) ([]int, error)
}

func NewRoleHandler(roleSvc *svc.RoleService) *RoleHandler {
	return &RoleHandler{RoleSvc: roleSvc}
}

// assertMenusInPackage 角色菜单是否超出当前租户套餐（对齐 NestJS assertMenusInTenantPackage）
func (h *RoleHandler) assertMenusInPackage(c *gin.Context, menuIDs []int) error {
	if h.AllowedMenuIDsFn == nil {
		return nil
	}
	return tenant.AssertMenusInPackage(c, h.AllowedMenuIDsFn, menuIDs)
}

func (h *RoleHandler) List(c *gin.Context) {
	var req dto.RoleListReq
	c.ShouldBindQuery(&req)
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		req.TenantID = &tid
	}
	roles, total, err := h.RoleSvc.List(req)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	// 对齐 NestJS: 只返回这几个字段
	rows := make([]map[string]interface{}, 0, len(roles))
	for _, r := range roles {
		rows = append(rows, map[string]interface{}{
			"roleId":     r.RoleID,
			"roleName":   r.RoleName,
			"roleKey":    r.RoleKey,
			"roleSort":   r.RoleSort,
			"status":     r.Status,
			"createTime": r.CreateTime,
			"createBy":   r.CreateBy,
			"remark":     r.Remark,
		})
	}
	response.OkPage(c, rows, total)
}

func (h *RoleHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("roleId"))
	// 租户校验：防跨租户读角色（对齐 NestJS findById tenantWhere）
	if ok, _ := h.RoleSvc.RoleExistsInTenant(id, tenant.TenantFilter(c)); !ok {
		response.Fail(c, "角色不存在")
		return
	}
	role, err := h.RoleSvc.GetByID(id)
	if err != nil {
		response.Fail(c, "角色不存在")
		return
	}
	response.Ok(c, role)
}

func isReservedAdminRoleKey(roleKey string) bool {
	return strings.EqualFold(strings.TrimSpace(roleKey), "admin")
}

func isSuperAdminOperator(c *gin.Context) bool {
	if middleware.GetUserID(c) != 1 || middleware.GetTenantID(c) != tenant.SystemTenantID {
		return false
	}
	if tid, ok := tenant.TenantIDForWrite(c); ok && tid != tenant.SystemTenantID {
		return false
	}
	return true
}

func (h *RoleHandler) Create(c *gin.Context) {
	var req dto.CreateRoleReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if req.RoleName == "" || req.RoleKey == "" {
		response.ValidationFailed(c, "角色名称/权限字符不能为空")
		return
	}
	if len(req.RoleName) > 30 || len(req.RoleKey) > 100 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	if isReservedAdminRoleKey(req.RoleKey) && !isSuperAdminOperator(c) {
		response.Fail(c, "非超级管理员禁止设置权限字符 admin")
		return
	}
	// roleKey 唯一性校验（对齐 NestJS findByRoleKey）
	if dup, _ := h.RoleSvc.RoleKeyExists(req.RoleKey, 0, tenant.TenantFilter(c)); dup {
		response.Fail(c, "角色权限字符已存在")
		return
	}
	// 角色菜单越权校验（对齐 NestJS assertMenusInTenantPackage）
	if err := h.assertMenusInPackage(c, req.MenuIds); err != nil {
		response.Fail(c, err.Error())
		return
	}
	role := basemodel.SysRole{
		RoleName: req.RoleName,
		RoleKey:  req.RoleKey,
		RoleSort: req.RoleSort,
		Status:   req.Status,
	}
	operator := middleware.GetUserName(c)
	role.CreateBy = operator
	role.UpdateBy = operator
	role.Remark = req.Remark
	// 新增角色落当前租户号（对齐 NestJS getRequiredTenantId）
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		role.TenantID = tid
	}
	if req.MenuCheckStrictly != nil && *req.MenuCheckStrictly {
		role.MenuCheckStrictly = true
	} else {
		role.MenuCheckStrictly = false
	}
	if req.DeptCheckStrictly != nil && *req.DeptCheckStrictly {
		role.DeptCheckStrictly = true
	} else {
		role.DeptCheckStrictly = false
	}
	if err := h.RoleSvc.CreateWithMenus(&role, req.MenuIds); err != nil {
		response.Fail(c, "创建失败")
		return
	}
	response.Created(c)
}

func (h *RoleHandler) Update(c *gin.Context) {
	var req dto.UpdateRoleReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	// 校验角色属于当前租户（对齐 NestJS addOrUpdate findById 校验）
	if ok, _ := h.RoleSvc.RoleExistsInTenant(req.RoleID, tenant.TenantFilter(c)); !ok {
		response.Fail(c, "角色不存在或不属于当前租户")
		return
	}
	if isReservedAdminRoleKey(req.RoleKey) && !isSuperAdminOperator(c) {
		response.Fail(c, "非超级管理员禁止设置权限字符 admin")
		return
	}
	if req.RoleKey != "" {
		if dup, _ := h.RoleSvc.RoleKeyExists(req.RoleKey, req.RoleID, tenant.TenantFilter(c)); dup {
			response.Fail(c, "角色权限字符已存在")
			return
		}
	}
	// 角色菜单越权校验（对齐 NestJS assertMenusInTenantPackage）
	if req.MenuIds != nil {
		if err := h.assertMenusInPackage(c, req.MenuIds); err != nil {
			response.Fail(c, err.Error())
			return
		}
	}
	role := basemodel.SysRole{
		RoleID:   req.RoleID,
		RoleName: req.RoleName,
		RoleKey:  req.RoleKey,
		RoleSort: req.RoleSort,
		Status:   req.Status,
	}
	role.UpdateBy = middleware.GetUserName(c)
	role.Remark = req.Remark
	if req.MenuCheckStrictly != nil && *req.MenuCheckStrictly {
		role.MenuCheckStrictly = true
	} else {
		role.MenuCheckStrictly = false
	}
	if req.DeptCheckStrictly != nil && *req.DeptCheckStrictly {
		role.DeptCheckStrictly = true
	} else {
		role.DeptCheckStrictly = false
	}
	if req.MenuIds != nil {
		if err := h.RoleSvc.UpdateWithMenus(&role, req.MenuIds); err != nil {
			response.Fail(c, "更新失败")
			return
		}
	} else {
		if err := h.RoleSvc.Update(&role); err != nil {
			response.Fail(c, "更新失败")
			return
		}
	}
	response.Ok(c)
}

func (h *RoleHandler) Delete(c *gin.Context) {
	idsStr := c.Param("roleIds")
	var ids []int
	for _, s := range strings.Split(idsStr, ",") {
		id, _ := strconv.Atoi(s)
		if id > 0 {
			ids = append(ids, id)
		}
	}
	if err := h.RoleSvc.Delete(ids, middleware.GetUserName(c), tenant.TenantFilter(c)); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

func (h *RoleHandler) Export(c *gin.Context) {
	var req dto.RoleListReq
	if err := c.ShouldBind(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	req.PageNum = 1
	req.PageSize = 10000
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		req.TenantID = &tid
	}

	roles, _, err := h.RoleSvc.List(req)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}

	rows := make([]map[string]interface{}, 0, len(roles))
	for _, role := range roles {
		rows = append(rows, map[string]interface{}{
			"roleId":   role.RoleID,
			"roleName": role.RoleName,
			"roleKey":  role.RoleKey,
			"roleSort": role.RoleSort,
			"status":   role.Status,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "roleId", label: "角色ID"},
		{key: "roleName", label: "角色名称"},
		{key: "roleKey", label: "角色权限字符串"},
		{key: "roleSort", label: "显示顺序"},
		{key: "status", label: "角色状态"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "role.xlsx", content)
}

// DataScope PUT /system/role/dataScope
func (h *RoleHandler) DataScope(c *gin.Context) {
	var req dto.DataScopeReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	// 校验角色属于当前租户（对齐 NestJS findById 校验，防跨租户改数据权限）
	if ok, _ := h.RoleSvc.RoleExistsInTenant(req.RoleID, tenant.TenantFilter(c)); !ok {
		response.Fail(c, "角色不存在或不属于当前租户")
		return
	}
	deptIDs := req.DeptIDs
	if req.DeptCheckStrictly != nil && *req.DeptCheckStrictly && h.RoleSvc.DeptSvc != nil {
		filteredIDs, err := h.RoleSvc.DeptSvc.ListByIdArrFilter(deptIDs)
		if err != nil {
			response.Fail(c, "查询部门权限失败")
			return
		}
		deptIDs = filteredIDs
	}
	if err := h.RoleSvc.UpdateDataScope(req.RoleID, req.DataScope, deptIDs, middleware.GetUserName(c)); err != nil {
		response.Fail(c, "操作失败")
		return
	}
	response.Ok(c)
}

// ChangeStatus PUT /system/role/changeStatus
func (h *RoleHandler) ChangeStatus(c *gin.Context) {
	var req dto.ChangeRoleStatusReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	// 校验角色属于当前租户（防跨租户改状态）
	if ok, _ := h.RoleSvc.RoleExistsInTenant(req.RoleID, tenant.TenantFilter(c)); !ok {
		response.Fail(c, "角色不存在或不属于当前租户")
		return
	}
	if err := h.RoleSvc.ChangeStatus(req.RoleID, req.Status, middleware.GetUserName(c)); err != nil {
		response.Fail(c, "操作失败")
		return
	}
	response.Ok(c)
}

// AllocatedList GET /system/role/authUser/allocatedList
func (h *RoleHandler) AllocatedList(c *gin.Context) {
	roleID, _ := strconv.Atoi(c.Query("roleId"))
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	users, total, err := h.RoleSvc.AllocatedUserList(roleID, c.Query("userName"), c.Query("phonenumber"), pageNum, pageSize, tenant.TenantFilter(c))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.OkPage(c, users, total)
}

// UnallocatedList GET /system/role/authUser/unallocatedList
func (h *RoleHandler) UnallocatedList(c *gin.Context) {
	roleID, _ := strconv.Atoi(c.Query("roleId"))
	pageNum, _ := strconv.Atoi(c.DefaultQuery("pageNum", "1"))
	pageSize, _ := strconv.Atoi(c.DefaultQuery("pageSize", "10"))
	users, total, err := h.RoleSvc.UnallocatedUserList(roleID, c.Query("userName"), c.Query("phonenumber"), pageNum, pageSize, tenant.TenantFilter(c))
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.OkPage(c, users, total)
}

// CancelAuthUser PUT /system/role/authUser/cancel
func (h *RoleHandler) CancelAuthUser(c *gin.Context) {
	var req dto.CancelAuthUserReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if err := h.RoleSvc.CancelAuthUser(req.RoleID, []int{req.UserID}, tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// CancelAllAuthUser PUT /system/role/authUser/cancelAll (query: roleId, userIds)
func (h *RoleHandler) CancelAllAuthUser(c *gin.Context) {
	roleID, _ := strconv.Atoi(c.Query("roleId"))
	userIdsStr := c.Query("userIds")
	var userIDs []int
	for _, s := range strings.Split(userIdsStr, ",") {
		id, _ := strconv.Atoi(strings.TrimSpace(s))
		if id > 0 {
			userIDs = append(userIDs, id)
		}
	}
	if err := h.RoleSvc.CancelAuthUser(roleID, userIDs, tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// SelectAllAuthUser PUT /system/role/authUser/selectAll (query: roleId, userIds)
func (h *RoleHandler) SelectAllAuthUser(c *gin.Context) {
	roleID, _ := strconv.Atoi(c.Query("roleId"))
	userIdsStr := c.Query("userIds")
	var userIDs []int
	for _, s := range strings.Split(userIdsStr, ",") {
		id, _ := strconv.Atoi(strings.TrimSpace(s))
		if id > 0 {
			userIDs = append(userIDs, id)
		}
	}
	if err := h.RoleSvc.SelectAllAuthUser(roleID, userIDs, tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// ========== MenuHandler ==========

// menuIsFrame 将 isFrame 字符串转为 int（对齐 NestJS 返回 number）
func menuIsFrame(s types.FlexString) int {
	if s == "0" {
		return 0
	}
	return 1
}

// ptrStrOrNil 解引用 *string，nil 返回 nil（JSON null），非 nil 空字符串也返回 nil（对齐 NestJS nullable 语义）
func ptrStrOrNil(s *string) interface{} {
	if s == nil || *s == "" {
		return nil
	}
	return *s
}

// menuToListVO 菜单列表 VO（对齐 NestJS: 不含 path/query/isCache/isFrame/visible/remark/mpath/updateTime/createBy）
func menuToListVO(m basemodel.SysMenu) map[string]interface{} {
	component := ptrStrOrNil(m.Component)
	perms := ptrStrOrNil(m.Perms)
	return map[string]interface{}{
		"menuId":     m.MenuID,
		"menuName":   m.MenuName,
		"parentId":   m.ParentID,
		"orderNum":   m.OrderNum,
		"component":  component,
		"menuType":   m.MenuType,
		"status":     m.Status,
		"perms":      perms,
		"icon":       m.Icon,
		"createTime": m.CreateTime,
	}
}

// menuToDetailVO 菜单详情 VO（对齐 NestJS: 不含 remark/mpath/updateTime/createBy）
func menuToDetailVO(m basemodel.SysMenu) map[string]interface{} {
	component := ptrStrOrNil(m.Component)
	query := ptrStrOrNil(m.Query)
	perms := ptrStrOrNil(m.Perms)
	return map[string]interface{}{
		"menuId":     m.MenuID,
		"menuName":   m.MenuName,
		"parentId":   m.ParentID,
		"orderNum":   m.OrderNum,
		"path":       m.Path,
		"component":  component,
		"query":      query,
		"isFrame":    menuIsFrame(m.IsFrame),
		"isCache":    m.IsCache,
		"menuType":   m.MenuType,
		"visible":    m.Visible,
		"status":     m.Status,
		"perms":      perms,
		"icon":       m.Icon,
		"createTime": m.CreateTime,
	}
}

type MenuHandler struct {
	MenuSvc *svc.MenuService
	// 租户套餐允许菜单查询（由 routes 注入），用于菜单树按套餐裁剪
	AllowedMenuIDsFn func(tenantID int) ([]int, error)
}

func NewMenuHandler(menuSvc *svc.MenuService) *MenuHandler {
	return &MenuHandler{MenuSvc: menuSvc}
}

// pruneMenuTree 按允许集裁剪菜单树：节点自身在集合内或有保留子节点则保留（对齐 NestJS pruneTree）
func pruneMenuTree(nodes []*svc.TreeNode, allowed map[int]bool) []*svc.TreeNode {
	result := make([]*svc.TreeNode, 0, len(nodes))
	for _, node := range nodes {
		children := pruneMenuTree(node.Children, allowed)
		if allowed[node.ID] || len(children) > 0 {
			node.Children = children
			result = append(result, node)
		}
	}
	return result
}

func (h *MenuHandler) List(c *gin.Context) {
	menuName := c.Query("menuName")
	status := c.Query("status")
	menus, err := h.MenuSvc.ListMenus(menuName, status)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(menus))
	for _, m := range menus {
		rows = append(rows, menuToListVO(m))
	}
	response.Ok(c, rows)
}

func (h *MenuHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("menuId"))
	menu, err := h.MenuSvc.GetMenuByID(id)
	if err != nil {
		if err == gorm.ErrRecordNotFound {
			response.Ok(c)
			return
		}
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, menuToDetailVO(*menu))
}

func (h *MenuHandler) Create(c *gin.Context) {
	var menu basemodel.SysMenu
	if err := c.ShouldBindJSON(&menu); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if menu.MenuName == "" {
		response.ValidationFailed(c, "菜单名称不能为空")
		return
	}
	if len(menu.MenuName) > 50 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	operator := middleware.GetUserName(c)
	menu.CreateBy = operator
	menu.UpdateBy = operator
	if err := h.MenuSvc.CreateMenu(&menu); err != nil {
		response.Fail(c, "创建失败")
		return
	}
	response.Created(c)
}

func (h *MenuHandler) Update(c *gin.Context) {
	var menu basemodel.SysMenu
	if err := c.ShouldBindJSON(&menu); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	menu.UpdateBy = middleware.GetUserName(c)
	if err := h.MenuSvc.UpdateMenu(&menu); err != nil {
		response.Fail(c, "更新失败")
		return
	}
	response.Ok(c)
}

func (h *MenuHandler) Delete(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("menuId"))
	if err := h.MenuSvc.DeleteMenu(id); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

// ListExclude GET /system/menu/list/exclude/:menuId — 排除自身及子菜单
func (h *MenuHandler) ListExclude(c *gin.Context) {
	menuID, _ := strconv.Atoi(c.Param("menuId"))
	menus, err := h.MenuSvc.ListMenusExclude(menuID)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	rows := make([]map[string]interface{}, 0, len(menus))
	for _, m := range menus {
		rows = append(rows, menuToListVO(m))
	}
	response.Ok(c, rows)
}

// Treeselect GET /system/menu/treeselect
func (h *MenuHandler) Treeselect(c *gin.Context) {
	tree, err := h.MenuSvc.MenuTreeselect()
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	// 租户管理员只见套餐内菜单（保留含套餐菜单的祖先），对齐 NestJS treeselect 裁剪
	if h.AllowedMenuIDsFn != nil {
		if ids, restricted, e := tenant.CurrentTenantAllowedMenuIDs(c, h.AllowedMenuIDsFn); e == nil && restricted {
			allowedSet := make(map[int]bool, len(ids))
			for _, id := range ids {
				allowedSet[id] = true
			}
			tree = pruneMenuTree(tree, allowedSet)
		}
	}
	response.Ok(c, tree)
}

// RoleMenuTreeselect GET /system/menu/roleMenuTreeselect/:roleId
func (h *MenuHandler) RoleMenuTreeselect(c *gin.Context) {
	roleID, _ := strconv.Atoi(c.Param("roleId"))
	data, err := h.MenuSvc.RoleMenuTreeselect(roleID)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	// 菜单树按租户套餐裁剪（对齐 NestJS，防越权看到套餐外菜单）
	if h.AllowedMenuIDsFn != nil {
		if ids, restricted, e := tenant.CurrentTenantAllowedMenuIDs(c, h.AllowedMenuIDsFn); e == nil && restricted {
			allowedSet := make(map[int]bool, len(ids))
			for _, id := range ids {
				allowedSet[id] = true
			}
			if menus, ok := data["menus"].([]*svc.TreeNode); ok {
				data["menus"] = pruneMenuTree(menus, allowedSet)
			}
		}
	}
	response.Ok(c, data)
}
