package handler

import (
	"errors"
	"fmt"
	"net/http"
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"

	"server_go/config"
	"server_go/internal/base/dto"
	"server_go/internal/base/middleware"
	svc "server_go/internal/base/service"
	"server_go/internal/base/tenant"
	"server_go/pkg/i18n"
	"server_go/pkg/response"
	"server_go/pkg/uploadguard"
)

type UserHandler struct {
	UserSvc   *svc.UserService
	ConfigSvc *svc.ConfigService
	UiPrefSvc *svc.UiPrefService
}

func NewUserHandler(userSvc *svc.UserService) *UserHandler {
	return &UserHandler{UserSvc: userSvc}
}

// List GET /system/user/list
func (h *UserHandler) List(c *gin.Context) {
	var req dto.UserListReq
	if err := c.ShouldBindQuery(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	req.PageNum, req.PageSize = svc.NormalizePageParams(req.PageNum, req.PageSize)
	// 从 DataScope middleware 取数据权限条件
	dataScope, _ := c.Get(middleware.CtxDataScope)
	dataScopeStr, _ := dataScope.(string)
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		req.TenantID = &tid
	}
	users, total, err := h.UserSvc.List(req, dataScopeStr)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.OkPage(c, users, total)
}

// GetByID GET /system/user/:userId
func (h *UserHandler) GetByID(c *gin.Context) {
	id, _ := strconv.Atoi(c.Param("userId"))
	user, err := h.UserSvc.GetByID(id)
	if err != nil {
		response.Fail(c, "用户不存在")
		return
	}
	response.Ok(c, user)
}

// Create POST /system/user
func (h *UserHandler) Create(c *gin.Context) {
	var req dto.CreateUserReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if req.User.UserName == "" || req.User.NickName == "" || req.User.Password == "" {
		response.ValidationFailed(c, "用户名/昵称/密码不能为空")
		return
	}
	if len(req.User.UserName) > 30 || len(req.User.NickName) > 30 {
		response.ValidationFailed(c, "字段长度超出限制")
		return
	}
	req.User.CreateBy = middleware.GetUserName(c)
	// 租户账号配额校验 + 落租户号（对齐 NestJS addUser validAccountCount + tenantId）
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		if err := h.UserSvc.ValidAccountCount(tid, 1); err != nil {
			response.Fail(c, err.Error())
			return
		}
		req.User.TenantID = tid
	}
	if err := h.UserSvc.CreateWithRelations(&req, tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Created(c)
}

// Update PUT /system/user
func (h *UserHandler) Update(c *gin.Context) {
	var req dto.UpdateUserReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	req.User.UpdateBy = middleware.GetUserName(c)
	// 校验用户属于当前租户（防跨租户改，对齐 NestJS findById 校验）
	if ok, _ := h.UserSvc.UserExistsInTenant(req.User.UserID, tenant.TenantFilter(c)); !ok {
		response.Fail(c, "用户不存在或不属于当前租户")
		return
	}
	if err := h.UserSvc.UpdateWithRelations(&req, tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// Delete DELETE /system/user/:userIds
func (h *UserHandler) Delete(c *gin.Context) {
	idsStr := c.Param("userIds")
	var ids []int
	for _, s := range strings.Split(idsStr, ",") {
		id, _ := strconv.Atoi(s)
		if id > 0 {
			ids = append(ids, id)
		}
	}
	if err := h.UserSvc.Delete(ids, middleware.GetUserName(c), tenant.TenantFilter(c)); err != nil {
		response.Fail(c, "删除失败")
		return
	}
	response.Ok(c)
}

// ResetPwd PUT /system/user/resetPwd
func (h *UserHandler) ResetPwd(c *gin.Context) {
	var req dto.ResetPwdReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if ok, _ := h.UserSvc.UserExistsInTenant(req.UserID, tenant.TenantFilter(c)); !ok {
		response.Fail(c, "用户不存在或不属于当前租户")
		return
	}
	if err := h.UserSvc.ResetPassword(req.UserID, req.Password, middleware.GetUserName(c)); err != nil {
		response.Fail(c, "重置失败")
		return
	}
	response.Ok(c)
}

// ChangeStatus PUT /system/user/changeStatus
func (h *UserHandler) ChangeStatus(c *gin.Context) {
	var req dto.ChangeUserStatusReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	if ok, _ := h.UserSvc.UserExistsInTenant(req.UserID, tenant.TenantFilter(c)); !ok {
		response.Fail(c, "用户不存在或不属于当前租户")
		return
	}
	if err := h.UserSvc.UpdateStatus(req.UserID, req.Status, middleware.GetUserName(c)); err != nil {
		response.Fail(c, "操作失败")
		return
	}
	response.Ok(c)
}

func (h *UserHandler) Export(c *gin.Context) {
	var req dto.UserListReq
	if err := c.ShouldBind(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	req.PageNum = 1
	req.PageSize = 10000

	dataScope, _ := c.Get(middleware.CtxDataScope)
	dataScopeStr, _ := dataScope.(string)
	if tid, ok := tenant.TenantIDForWrite(c); ok {
		req.TenantID = &tid
	}
	users, _, err := h.UserSvc.List(req, dataScopeStr)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}

	rows := make([]map[string]interface{}, 0, len(users))
	for _, user := range users {
		rows = append(rows, map[string]interface{}{
			"userId":      user.UserID,
			"userName":    user.UserName,
			"nickName":    user.NickName,
			"phonenumber": user.Phonenumber,
			"status":      user.Status,
		})
	}
	content, err := writeExcelWorkbook([]excelColumn{
		{key: "userId", label: "用户Id"},
		{key: "userName", label: "用户账号"},
		{key: "nickName", label: "用户昵称"},
		{key: "phonenumber", label: "手机号码"},
		{key: "status", label: "帐号状态"},
	}, rows)
	if err != nil {
		response.Fail(c, "导出失败")
		return
	}
	sendExcelFile(c, "user.xlsx", content)
}

func (h *UserHandler) ImportTemplate(c *gin.Context) {
	content, err := writeExcelTemplate(
		[]string{"userName", "nickName", "phonenumber", "password", "status", "deptId"},
		[]string{"用户账号", "用户昵称", "手机号码", "密码", "帐号状态", "部门编号(可选)"},
	)
	if err != nil {
		response.Fail(c, "生成模板失败")
		return
	}
	sendExcelFile(c, "user_template.xlsx", content)
}

func (h *UserHandler) ImportData(c *gin.Context) {
	if c.Request.ContentLength > uploadguard.MaxSingleBodySize {
		response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "文件大小超过 20MB 限制")
		return
	}
	uploadguard.LimitRequestBody(c, uploadguard.MaxSingleBodySize)

	fileHeader, err := c.FormFile("file")
	if err != nil {
		if uploadguard.IsBodyTooLarge(err) {
			response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "文件大小超过 20MB 限制")
			return
		}
		response.Fail(c, "请选择导入文件")
		return
	}
	vf, err := uploadguard.ReadAndValidate(fileHeader, uploadguard.KindExcel, uploadguard.MaxUploadSize)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	rows, err := readExcelRowsFromBytes(vf.Content)
	if err != nil || len(rows) < 2 {
		response.Fail(c, "文件格式错误")
		return
	}

	expected := []string{"userName", "nickName", "phonenumber", "password", "status"}
	for index, key := range expected {
		if index >= len(rows[0]) || strings.TrimSpace(rows[0][index]) != key {
			response.Fail(c, "文件格式错误")
			return
		}
	}

	importRows := make([]dto.ImportedUserRow, 0, len(rows))
	for _, row := range rows[2:] {
		if len(row) == 0 {
			continue
		}
		record := dto.ImportedUserRow{}
		if len(row) > 0 {
			record.UserName = strings.TrimSpace(row[0])
		}
		if len(row) > 1 {
			record.NickName = strings.TrimSpace(row[1])
		}
		if len(row) > 2 {
			record.Phonenumber = strings.TrimSpace(row[2])
		}
		if len(row) > 3 {
			record.Password = strings.TrimSpace(row[3])
		}
		if len(row) > 4 {
			record.Status = strings.TrimSpace(row[4])
		}
		// 可选第 6 列 deptId（对齐 NestJS 导入支持 deptId；归属校验在 service 内做）
		if len(row) > 5 {
			if v := strings.TrimSpace(row[5]); v != "" {
				if id, e := strconv.Atoi(v); e == nil {
					record.DeptID = &id
				}
			}
		}
		if record.UserName == "" && record.NickName == "" && record.Phonenumber == "" && record.Password == "" && record.Status == "" {
			continue
		}
		importRows = append(importRows, record)
	}

	// 租户账号配额校验 + 落租户号（对齐 NestJS import validAccountCount + tenantId）
	tid, scoped := tenant.TenantIDForWrite(c)
	if scoped {
		if err := h.UserSvc.ValidAccountCount(tid, len(importRows)); err != nil {
			response.Fail(c, err.Error())
			return
		}
	}
	createdCount, importErr := h.UserSvc.ImportUsers(importRows, middleware.GetUserName(c), tid, scoped)
	if importErr != nil {
		response.Fail(c, importErr.Error())
		return
	}
	response.OkMsg(c, fmt.Sprintf("导入成功，共新增 %d 条", createdCount))
}

// GetPostAndRole GET /system/user — 新增/编辑弹窗获取角色和岗位列表
func (h *UserHandler) GetPostAndRole(c *gin.Context) {
	data, err := h.UserSvc.GetUserWithRolesAndPosts(0, tenant.TenantFilter(c), "")
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, data)
}

// GetUserInfoByID GET /system/user/:userId — 编辑时带用户信息
func (h *UserHandler) GetUserInfoByID(c *gin.Context) {
	userID, _ := strconv.Atoi(c.Param("userId"))
	if userID <= 0 {
		response.Ok(c)
		return
	}
	scope, _ := c.Get(middleware.CtxDataScope)
	dataScope, _ := scope.(string)
	data, err := h.UserSvc.GetUserWithRolesAndPosts(userID, tenant.TenantFilter(c), dataScope)
	if err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			response.FailBiz(c, middleware.GetLang(c), i18n.Biz("NOT_FOUND", nil))
			return
		}
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, data)
}

// GetProfile GET /system/user/profile
func (h *UserHandler) GetProfile(c *gin.Context) {
	userID := middleware.GetUserID(c)
	data, err := h.UserSvc.GetProfile(userID)
	if err != nil {
		response.Fail(c, "获取用户信息失败")
		return
	}
	response.Ok(c, data)
}

// PaginationPref GET /system/user/pref/pagination — 个人分页偏好（挡位配置 + 各位置选择的 pageSize），登录即可访问
func (h *UserHandler) PaginationPref(c *gin.Context) {
	userID := middleware.GetUserID(c)
	prefMap, pageSizes, err := h.UiPrefSvc.GetPagination(userID)
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, gin.H{"pageSizes": pageSizes, "pagination": prefMap})
}

// UpdatePaginationPref PUT /system/user/pref/pagination — 保存个人某位置选择的 pageSize
func (h *UserHandler) UpdatePaginationPref(c *gin.Context) {
	var req dto.UpdatePaginationPrefReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	userID := middleware.GetUserID(c)
	if err := h.UiPrefSvc.SetPagination(userID, req.Key, req.Size); err != nil {
		response.Fail(c, "保存失败")
		return
	}
	response.Ok(c, nil)
}

// UpdateProfile PUT /system/user/profile
func (h *UserHandler) UpdateProfile(c *gin.Context) {
	var req map[string]interface{}
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	userID := middleware.GetUserID(c)
	// 只允许更新安全字段
	allowed := map[string]string{
		"nickName":    "nick_name",
		"email":       "email",
		"phonenumber": "phonenumber",
		"sex":         "sex",
	}
	updates := make(map[string]interface{})
	for jsonKey, dbCol := range allowed {
		if v, ok := req[jsonKey]; ok {
			updates[dbCol] = v
		}
	}
	if len(updates) == 0 {
		response.Ok(c)
		return
	}
	if err := h.UserSvc.UpdateProfile(userID, updates); err != nil {
		response.Fail(c, "更新失败")
		return
	}
	response.Ok(c)
}

// UpdatePwd PUT /system/user/profile/updatePwd
func (h *UserHandler) UpdatePwd(c *gin.Context) {
	var req dto.UpdateProfilePwdReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	userID := middleware.GetUserID(c)
	if err := h.UserSvc.UpdateSelfPassword(userID, req.OldPassword, req.NewPassword); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}

// UploadAvatar POST /system/user/profile/avatar
// 对齐 NestJS: 前端发 FormData 含 avatarfile 字段，后端经严格图片白名单+魔数校验后落盘并更新头像
func (h *UserHandler) UploadAvatar(c *gin.Context) {
	userID := middleware.GetUserID(c)
	if c.Request.ContentLength > uploadguard.MaxSingleBodySize {
		response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "文件大小超过 20MB 限制")
		return
	}
	uploadguard.LimitRequestBody(c, uploadguard.MaxSingleBodySize)

	file, err := c.FormFile("avatarfile")
	if err != nil {
		if uploadguard.IsBodyTooLarge(err) {
			response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "文件大小超过 20MB 限制")
			return
		}
		response.Fail(c, "请选择头像文件")
		return
	}
	vf, err := uploadguard.ReadAndValidate(file, uploadguard.KindAvatar, uploadguard.MaxUploadSize)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}
	_, urlPath, err := uploadguard.SaveValidatedToLocal(config.C.App.UploadPath, vf)
	if err != nil {
		response.Fail(c, "保存文件失败")
		return
	}
	updates := map[string]interface{}{"avatar": urlPath}
	if err := h.UserSvc.UpdateProfile(userID, updates); err != nil {
		response.Fail(c, "更新失败")
		return
	}
	response.Ok(c, map[string]interface{}{
		"imgUrl": urlPath,
	})
}

// GetAuthRole GET /system/user/authRole/:userId
func (h *UserHandler) GetAuthRole(c *gin.Context) {
	userID, _ := strconv.Atoi(c.Param("userId"))
	data, err := h.UserSvc.GetAuthRole(userID, tenant.TenantFilter(c))
	if err != nil {
		response.Fail(c, "查询失败")
		return
	}
	response.Ok(c, data)
}

// UpdateAuthRole PUT /system/user/authRole (query: userId, roleIds)
func (h *UserHandler) UpdateAuthRole(c *gin.Context) {
	userID, _ := strconv.Atoi(c.Query("userId"))
	roleIdsStr := c.Query("roleIds")
	var roleIDs []int
	for _, s := range strings.Split(roleIdsStr, ",") {
		id, _ := strconv.Atoi(strings.TrimSpace(s))
		if id > 0 {
			roleIDs = append(roleIDs, id)
		}
	}
	if err := h.UserSvc.UpdateAuthRole(userID, roleIDs, middleware.GetUserName(c), tenant.TenantFilter(c)); err != nil {
		response.Fail(c, err.Error())
		return
	}
	response.Ok(c)
}
