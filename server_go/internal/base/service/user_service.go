package service

import (
	"context"
	"encoding/json"
	"fmt"
	"strings"
	"time"

	"gorm.io/gorm"

	"server_go/internal/base/dto"
	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

type UserService struct {
	DB *gorm.DB
}

var userLog = logger.Named("UserService")

func NewUserService(db *gorm.DB) *UserService {
	return &UserService{DB: db}
}

func (s *UserService) List(req dto.UserListReq, dataScope string) ([]basemodel.SysUser, int64, error) {
	var users []basemodel.SysUser
	var total int64

	// 对齐 NestJS: leftJoin dept（去掉 user2 inner join，create_by 可能为空）
	q := s.DB.Table("sys_user AS user").
		Joins("LEFT JOIN sys_dept AS dept ON user.dept_dept_id = dept.dept_id").
		Where("user.del_flag = '0'")

	if req.TenantID != nil {
		q = q.Where("user.tenant_id = ?", *req.TenantID)
	}
	if req.UserName != "" {
		q = q.Where("user.user_name LIKE ?", "%"+req.UserName+"%")
	}
	if req.Phonenumber != "" {
		q = q.Where("user.phonenumber LIKE ?", "%"+req.Phonenumber+"%")
	}
	if req.Status != "" {
		q = q.Where("user.status = ?", req.Status)
	}
	if req.DeptID != nil {
		// 部门筛选: 包含子部门（对齐 NestJS mpath 语义）
		q = q.Where("concat('.',dept.mpath) LIKE ?", fmt.Sprintf("%%.%d.%%", *req.DeptID))
	}
	if b, ok := utils.BizBeginToUtc(req.BeginTime); ok {
		q = q.Where("user.create_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(req.EndTime); ok {
		q = q.Where("user.create_time < ?", e)
	}
	if dataScope != "" {
		q = q.Where(dataScope)
	}

	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	if req.PageNum < 1 {
		req.PageNum = 1
	}
	if req.PageSize < MinPageSize {
		req.PageSize = DefaultPageSize
	}
	offset := (req.PageNum - 1) * req.PageSize
	err := q.Select("user.*, dept.dept_name AS dept_dept_name").Offset(offset).Limit(req.PageSize).Order("user.create_time ASC, user.user_id ASC").Find(&users).Error
	for i := range users {
		// deptId 为 0 时对齐 NestJS 返回 null
		if users[i].DeptID != nil && *users[i].DeptID == 0 {
			users[i].DeptID = nil
		}
		if users[i].DeptDeptName != "" {
			users[i].Dept = &basemodel.UserDept{DeptName: users[i].DeptDeptName}
		} else {
			// 无部门时对齐 NestJS 返回 null
			users[i].Dept = nil
		}
	}
	return users, total, err
}

func (s *UserService) GetByID(userID int) (*basemodel.SysUser, error) {
	var user basemodel.SysUser
	err := s.DB.Where("user_id = ? AND del_flag = '0'", userID).First(&user).Error
	return &user, err
}

// UserExistsInTenant 用户是否存在且属于当前租户（tenantID=nil 不限），对齐 NestJS findById 租户校验
func (s *UserService) UserExistsInTenant(userID int, tenantID *int) (bool, error) {
	q := s.DB.Model(&basemodel.SysUser{}).Where("user_id = ? AND del_flag = '0'", userID)
	if tenantID != nil {
		q = q.Where("tenant_id = ?", *tenantID)
	}
	var count int64
	err := q.Count(&count).Error
	return count > 0, err
}

// ValidAccountCount 校验当前租户账号数未超套餐上限（account_count=0 不限；系统租户/租户不存在不限）
// 对齐 NestJS sys_user.service.ts validAccountCount，由 handler 传入当前请求租户号
func (s *UserService) ValidAccountCount(tenantID, addCount int) error {
	if tenantID == 0 {
		return nil
	}
	var accountCount int
	if err := s.DB.Table("sys_tenant").Select("account_count").Where("tenant_id = ? AND del_flag = '0'", tenantID).Take(&accountCount).Error; err != nil {
		return nil // 租户不存在 → 跳过（对齐 NestJS !tenant return）
	}
	if accountCount <= 0 {
		return nil // 0 = 不限
	}
	var current int64
	if err := s.DB.Model(&basemodel.SysUser{}).Where("tenant_id = ? AND del_flag = '0'", tenantID).Count(&current).Error; err != nil {
		return err
	}
	if int(current)+addCount > accountCount {
		return fmt.Errorf("当前租户账号数已达上限（%d），无法新增", accountCount)
	}
	return nil
}

func (s *UserService) Create(user *basemodel.SysUser) error {
	// 新增用户密码统一用 bcrypt（对齐 NestJS）
	if user.Password != "" {
		hash, err := utils.HashBcrypt(user.Password)
		if err != nil {
			return fmt.Errorf("密码加密失败")
		}
		user.Password = hash
		user.Salt = ""
	}
	return s.DB.Create(user).Error
}

func dedupePositiveInts(ids []int) []int {
	unique := make([]int, 0, len(ids))
	seen := make(map[int]struct{}, len(ids))
	for _, id := range ids {
		if id <= 0 {
			continue
		}
		if _, dup := seen[id]; dup {
			continue
		}
		seen[id] = struct{}{}
		unique = append(unique, id)
	}
	return unique
}

// validateUserRelationsInTenant 校验用户绑定的部门、角色、岗位均存在、未删除且属于当前租户
func (s *UserService) validateUserRelationsInTenant(deptID *int, roleIDs, postIDs []int, tenantID *int) ([]int, []int, error) {
	if deptID != nil && *deptID > 0 {
		q := s.DB.Model(&basemodel.SysDept{}).Where("dept_id = ? AND del_flag = '0'", *deptID)
		if tenantID != nil {
			q = q.Where("tenant_id = ?", *tenantID)
		}
		var count int64
		if err := q.Count(&count).Error; err != nil {
			return nil, nil, err
		}
		if count == 0 {
			return nil, nil, fmt.Errorf("部门不存在或不属于当前租户")
		}
	}

	uniqueRoleIDs := dedupePositiveInts(roleIDs)
	if len(uniqueRoleIDs) > 0 {
		q := s.DB.Model(&basemodel.SysRole{}).Where("role_id IN ? AND del_flag = '0'", uniqueRoleIDs)
		if tenantID != nil {
			q = q.Where("tenant_id = ?", *tenantID)
		}
		var matched int64
		if err := q.Count(&matched).Error; err != nil {
			return nil, nil, err
		}
		if matched != int64(len(uniqueRoleIDs)) {
			return nil, nil, fmt.Errorf("存在无效或不属于当前租户的角色")
		}
	}

	uniquePostIDs := dedupePositiveInts(postIDs)
	if len(uniquePostIDs) > 0 {
		q := s.DB.Model(&basemodel.SysPost{}).Where("post_id IN ?", uniquePostIDs)
		if tenantID != nil {
			q = q.Where("tenant_id = ?", *tenantID)
		}
		var matched int64
		if err := q.Count(&matched).Error; err != nil {
			return nil, nil, err
		}
		if matched != int64(len(uniquePostIDs)) {
			return nil, nil, fmt.Errorf("存在无效或不属于当前租户的岗位")
		}
	}

	return uniqueRoleIDs, uniquePostIDs, nil
}

// CreateWithRelations 新增用户 + 写 sys_user_post/sys_user_role 关联（对齐 NestJS sys_user.service.ts:160-174）
func (s *UserService) CreateWithRelations(req *dto.CreateUserReq, tenantID *int) error {
	// 检查用户名是否已存在
	var count int64
	if err := s.DB.Model(&basemodel.SysUser{}).Where("user_name = ? AND del_flag = '0'", req.User.UserName).Count(&count).Error; err != nil {
		return err
	}
	if count > 0 {
		return fmt.Errorf("该用户名已存在，请更换")
	}
	if err := s.assertNoSuperAdminRole(req.RoleIds); err != nil {
		return err
	}
	uniqueRoleIDs, uniquePostIDs, err := s.validateUserRelationsInTenant(req.User.DeptID, req.RoleIds, req.PostIds, tenantID)
	if err != nil {
		return err
	}

	return s.DB.Transaction(func(tx *gorm.DB) error {
		// 密码 bcrypt
		if req.User.Password != "" {
			hash, err := utils.HashBcrypt(req.User.Password)
			if err != nil {
				return fmt.Errorf("密码加密失败")
			}
			req.User.Password = hash
			req.User.Salt = ""
		}
		now := time.Now().UTC()
		req.User.CreateTime = types.FlexTime{now}
		req.User.UpdateTime = types.FlexTime{now}
		if err := tx.Create(&req.User).Error; err != nil {
			return err
		}
		uid := req.User.UserID
		// 写岗位关联
		for _, postId := range uniquePostIDs {
			if err := tx.Exec("INSERT INTO sys_user_post (user_id, post_id) VALUES (?, ?)", uid, postId).Error; err != nil {
				return err
			}
		}
		// 写角色关联
		for _, roleId := range uniqueRoleIDs {
			if err := tx.Exec("INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)", uid, roleId).Error; err != nil {
				return err
			}
		}
		return nil
	})
}

func (s *UserService) Update(user *basemodel.SysUser) error {
	return s.DB.Model(user).Where("user_id = ?", user.UserID).
		Omit("password", "salt").Updates(user).Error
}

// UpdateWithRelations 编辑用户 + 重建 sys_user_post/sys_user_role 关联（对齐 NestJS sys_user.service.ts:212）
func (s *UserService) UpdateWithRelations(req *dto.UpdateUserReq, tenantID *int) error {
	userId := req.User.UserID

	// 超管账号(user_id=1)不经用户管理编辑(防剥离其 admin 角色锚点)
	if isSuperAdminUser(userId) {
		return fmt.Errorf("超级管理员账号受保护，不允许该操作")
	}

	// 查变更前的用户状态，用于安全缓存失效判断
	var existingUser basemodel.SysUser
	existingQ := s.DB.Where("user_id = ? AND del_flag = '0'", userId)
	if tenantID != nil {
		existingQ = existingQ.Where("tenant_id = ?", *tenantID)
	}
	if err := existingQ.First(&existingUser).Error; err != nil {
		return fmt.Errorf("该用户不存在")
	}

	// userName 唯一性（排除自身）
	if req.User.UserName != "" {
		var sameNameUser basemodel.SysUser
		err := s.DB.Where("user_name = ? AND del_flag = '0' AND user_id != ?", req.User.UserName, userId).First(&sameNameUser).Error
		if err == nil {
			return fmt.Errorf("该用户名已存在，请更换")
		}
		if err != gorm.ErrRecordNotFound {
			return fmt.Errorf("用户名查重失败")
		}
	}

	// 记录变更前的角色
	var currentRoleIDs []int
	if err := s.DB.Raw("SELECT role_id FROM sys_user_role WHERE user_id = ?", userId).Scan(&currentRoleIDs).Error; err != nil {
		return fmt.Errorf("查询原角色失败")
	}
	currentRoleSet := make(map[int]bool, len(currentRoleIDs))
	for _, id := range currentRoleIDs {
		currentRoleSet[id] = true
	}

	if err := s.assertNoSuperAdminRole(req.RoleIds); err != nil {
		return err
	}
	uniqueRoleIDs, uniquePostIDs, err := s.validateUserRelationsInTenant(req.User.DeptID, req.RoleIds, req.PostIds, tenantID)
	if err != nil {
		return err
	}
	err = s.DB.Transaction(func(tx *gorm.DB) error {
		req.User.UpdateTime = types.FlexTime{time.Now().UTC()}
		if err := tx.Model(&req.User).Where("user_id = ?", userId).
			Omit("password", "salt").Updates(&req.User).Error; err != nil {
			return err
		}
		// 删旧关联
		if err := tx.Exec("DELETE FROM sys_user_post WHERE user_id = ?", userId).Error; err != nil {
			return err
		}
		if err := tx.Exec("DELETE FROM sys_user_role WHERE user_id = ?", userId).Error; err != nil {
			return err
		}
		// 写新岗位关联
		for _, postId := range uniquePostIDs {
			if err := tx.Exec("INSERT INTO sys_user_post (user_id, post_id) VALUES (?, ?)", userId, postId).Error; err != nil {
				return err
			}
		}
		// 写新角色关联
		for _, roleId := range uniqueRoleIDs {
			if err := tx.Exec("INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)", userId, roleId).Error; err != nil {
				return err
			}
		}
		return nil
	})
	if err != nil {
		return err
	}

	// 安全字段变更检测（对齐 NestJS sys_user.service.ts:239-267）
	newRoleSet := make(map[int]bool, len(uniqueRoleIDs))
	for _, id := range uniqueRoleIDs {
		newRoleSet[id] = true
	}
	roleChanged := len(currentRoleSet) != len(newRoleSet)
	if !roleChanged {
		for id := range currentRoleSet {
			if !newRoleSet[id] {
				roleChanged = true
				break
			}
		}
	}

	oldDeptID := 0
	if existingUser.DeptID != nil {
		oldDeptID = *existingUser.DeptID
	}
	newDeptID := 0
	if req.User.DeptID != nil {
		newDeptID = *req.User.DeptID
	}
	deptChanged := oldDeptID != newDeptID

	statusChanged := req.User.Status != "" && existingUser.Status != req.User.Status

	multiSessionTurnedOff := req.HasAllowMultiSession && req.User.AllowMultiSession == 0 && existingUser.AllowMultiSession != 0

	securityFieldChanged := roleChanged || deptChanged || statusChanged || multiSessionTurnedOff

	if securityFieldChanged {
		if err := s.invalidateSecurityCache(userId, true); err != nil {
			return err
		}
	} else {
		// 非安全字段：刷新在线会话的 Redis 显示缓存（不踢下线）
		ctx := context.Background()
		nameTTL := rds.Client.TTL(ctx, rediskey.AdminName(userId)).Val()
		if nameTTL > 0 {
			pipe := rds.Client.Pipeline()
			if req.User.UserName != "" {
				pipe.Set(ctx, rediskey.AdminName(userId), req.User.UserName, nameTTL)
			}
			if req.User.NickName != "" {
				pipe.Set(ctx, rediskey.AdminNickName(userId), req.User.NickName, nameTTL)
			}
			if _, err := pipe.Exec(ctx); err != nil {
				userLog.Warnf("refresh display cache failed user=%d: %v", userId, err)
			}
		}
	}
	return nil
}

// isSuperAdminUser 超级管理员账号固定 user_id=1，受保护：禁止停用/改角色/重置密码/删除
func isSuperAdminUser(userID int) bool { return userID == 1 }

// assertNoSuperAdminRole 禁止经管理接口把超级管理员角色(role_key='admin')授予账号，防绕过角色锚点保护(#21/#24)
func (s *UserService) assertNoSuperAdminRole(roleIDs []int) error {
	if len(roleIDs) == 0 {
		return nil
	}
	var count int64
	if err := s.DB.Model(&basemodel.SysRole{}).Where("role_id IN ? AND role_key = 'admin'", roleIDs).Count(&count).Error; err != nil {
		return err
	}
	if count > 0 {
		return fmt.Errorf("超级管理员角色不允许通过该接口分配")
	}
	return nil
}

func (s *UserService) Delete(userIDs []int, updateBy string, tenantID *int) error {
	for _, userID := range userIDs {
		if isSuperAdminUser(userID) {
			return fmt.Errorf("超级管理员账号不允许删除")
		}
	}
	q := s.DB.Model(&basemodel.SysUser{}).Where("user_id IN ?", userIDs)
	if tenantID != nil {
		q = q.Where("tenant_id = ?", *tenantID) // 防跨租户删（对齐 NestJS delete tenantWhere）
	}
	if err := q.Updates(map[string]interface{}{
		"del_flag":    "2",
		"update_by":   updateBy,
		"update_time": time.Now().UTC(),
	}).Error; err != nil {
		return err
	}
	for _, userID := range userIDs {
		if err := s.clearAllUserCache(userID); err != nil {
			return err
		}
	}
	return nil
}

func (s *UserService) ResetPassword(userID int, password, updateBy string) error {
	if isSuperAdminUser(userID) {
		return fmt.Errorf("超级管理员账号受保护，不允许该操作")
	}
	// 新密码用 bcrypt（对齐 NestJS sys_user.service.ts:308-316）
	hash, err := utils.HashBcrypt(password)
	if err != nil {
		return fmt.Errorf("密码加密失败")
	}
	if err := s.DB.Model(&basemodel.SysUser{}).Where("user_id = ?", userID).
		Updates(map[string]interface{}{
			"password":    hash,
			"salt":        "",
			"update_by":   updateBy,
			"update_time": time.Now().UTC(),
		}).Error; err != nil {
		return err
	}
	return s.invalidateUserSessions(userID, true)
}

func (s *UserService) UpdateStatus(userID int, status, updateBy string) error {
	if isSuperAdminUser(userID) {
		return fmt.Errorf("超级管理员账号受保护，不允许该操作")
	}
	var existing basemodel.SysUser
	if err := s.DB.Select("user_id", "status").Where("user_id = ?", userID).First(&existing).Error; err != nil {
		return err
	}

	if err := s.DB.Model(&basemodel.SysUser{}).Where("user_id = ?", userID).
		Updates(map[string]interface{}{
			"status":      status,
			"update_by":   updateBy,
			"update_time": time.Now().UTC(),
		}).Error; err != nil {
		return err
	}

	if existing.Status != status {
		return s.invalidateSecurityCache(userID, true)
	}
	return nil
}

// SetUserRoles 设置用户角色
func (s *UserService) SetUserRoles(userID int, roleIDs []int) error {
	if err := s.assertNoSuperAdminRole(roleIDs); err != nil {
		return err
	}
	return s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Exec("DELETE FROM sys_user_role WHERE user_id = ?", userID).Error; err != nil {
			return err
		}
		for _, rid := range roleIDs {
			if err := tx.Exec("INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)", userID, rid).Error; err != nil {
				return err
			}
		}
		return nil
	})
}

// GetUserWithRolesAndPosts 获取用户详情 + 角色 + 岗位（编辑弹窗用）
func (s *UserService) GetUserWithRolesAndPosts(userID int, tenantID *int, dataScope string) (map[string]interface{}, error) {
	// 所有岗位和角色（给下拉框用）
	var posts []basemodel.SysPost
	postQuery := s.DB.Order("post_sort")
	if tenantID != nil {
		postQuery = postQuery.Where("tenant_id = ?", *tenantID)
	}
	if err := postQuery.Find(&posts).Error; err != nil {
		return nil, err
	}
	var roles []basemodel.SysRole
	roleQuery := s.DB.Where("del_flag = '0'").Order("role_sort")
	if tenantID != nil {
		roleQuery = roleQuery.Where("tenant_id = ?", *tenantID)
	}
	if err := roleQuery.Find(&roles).Error; err != nil {
		return nil, err
	}

	// 顶层 posts/roles 用精简 VO（对齐 NestJS getUserInfoForAdd 只返回有限字段）
	postListVOs := make([]map[string]interface{}, 0, len(posts))
	for _, p := range posts {
		postListVOs = append(postListVOs, postToAddFormVO(p))
	}
	roleListVOs := make([]map[string]interface{}, 0, len(roles))
	for _, r := range roles {
		roleListVOs = append(roleListVOs, roleToAddFormVO(r))
	}

	result := map[string]interface{}{
		"posts": postListVOs,
		"roles": roleListVOs,
	}

	// 如果有指定用户，还要带出用户信息和已选 IDs
	if userID > 0 {
		var user basemodel.SysUser
		userQuery := s.DB.Table("sys_user AS user").Select("user.*").
			Joins("LEFT JOIN sys_dept AS dept ON user.dept_dept_id = dept.dept_id").
			Where("user.user_id = ? AND user.del_flag = '0'", userID)
		if tenantID != nil {
			userQuery = userQuery.Where("user.tenant_id = ?", *tenantID)
		}
		if dataScope != "" {
			userQuery = userQuery.Where(dataScope)
		}
		if err := userQuery.Take(&user).Error; err != nil {
			return nil, err
		}

		postIDs := []int{}
		if err := s.DB.Raw("SELECT post_id FROM sys_user_post WHERE user_id = ?", userID).Scan(&postIDs).Error; err != nil {
			return nil, err
		}
		roleIDs := []int{}
		if err := s.DB.Raw("SELECT role_id FROM sys_user_role WHERE user_id = ?", userID).Scan(&roleIDs).Error; err != nil {
			return nil, err
		}

		// 加载 dept（对齐 NestJS userAllInfo leftJoinAndMapOne dept）
		var deptMap interface{}
		if user.DeptID != nil {
			var dept basemodel.SysDept
			if err := s.DB.Where("dept_id = ? AND del_flag = '0'", *user.DeptID).First(&dept).Error; err == nil {
				user.Dept = &basemodel.UserDept{DeptName: dept.DeptName}
				deptMap = map[string]interface{}{
					"deptId":       dept.DeptID,
					"parentDeptId": dept.ParentDeptID,
					"deptName":     dept.DeptName,
					"orderNum":     dept.OrderNum,
					"leader":       dept.Leader,
					"phone":        dept.Phone,
					"email":        dept.Email,
					"status":       dept.Status,
					"delFlag":      dept.DelFlag,
					"mpath":        dept.Mpath,
					"remark":       dept.Remark,
					"createTime":   dept.CreateTime,
					"updateTime":   dept.UpdateTime,
					"createBy":     dept.CreateBy,
					"updateBy":     dept.UpdateBy,
				}
			}
		}

		// 加载用户自己的 posts/roles（对齐 NestJS userAllInfo leftJoinAndMapMany）
		var userPosts []basemodel.SysPost
		if err := s.DB.Raw(`
			SELECT p.* FROM sys_post p
			INNER JOIN sys_user_post up ON up.post_id = p.post_id
			WHERE up.user_id = ?
		`, userID).Scan(&userPosts).Error; err != nil {
			return nil, err
		}
		if userPosts == nil {
			userPosts = []basemodel.SysPost{}
		}
		var userRoles []basemodel.SysRole
		if err := s.DB.Raw(`
			SELECT r.* FROM sys_role r
			INNER JOIN sys_user_role ur ON ur.role_id = r.role_id
			WHERE ur.user_id = ? AND r.del_flag = '0'
		`, userID).Scan(&userRoles).Error; err != nil {
			return nil, err
		}
		if userRoles == nil {
			userRoles = []basemodel.SysRole{}
		}

		// 构建精简 VO（对齐 NestJS 只返回有限字段）
		postVOs := make([]map[string]interface{}, 0, len(userPosts))
		for _, p := range userPosts {
			postVOs = append(postVOs, postToUserVO(p))
		}
		roleVOs := make([]map[string]interface{}, 0, len(userRoles))
		for _, r := range userRoles {
			roleVOs = append(roleVOs, roleToUserVO(r))
		}

		// 序列化 user 为 map，注入精简 posts/roles/dept
		userJSON, err := json.Marshal(user)
		if err != nil {
			return nil, err
		}
		var userData map[string]interface{}
		if err := json.Unmarshal(userJSON, &userData); err != nil {
			return nil, err
		}
		if deptMap != nil {
			userData["dept"] = deptMap
		}
		userData["posts"] = postVOs
		userData["roles"] = roleVOs

		result["user"] = userData
		result["postIds"] = postIDs
		result["roleIds"] = roleIDs
	}

	return result, nil
}

// GetProfile 获取当前用户的 profile 信息（对齐 NestJS: 包含 dept/posts/roles 对象）
func (s *UserService) GetProfile(userID int) (map[string]interface{}, error) {
	var user basemodel.SysUser
	if err := s.DB.Where("user_id = ? AND del_flag = '0'", userID).First(&user).Error; err != nil {
		return nil, err
	}

	// 加载 dept 信息（前端读 data.dept.deptName）
	var dept *basemodel.SysDept
	if user.DeptID != nil {
		var d basemodel.SysDept
		if err := s.DB.Where("dept_id = ? AND del_flag = '0'", *user.DeptID).First(&d).Error; err == nil {
			dept = &d
		}
	}

	// 用户的角色对象
	var roleObjs []basemodel.SysRole
	if err := s.DB.Raw(`
		SELECT r.* FROM sys_role r
		INNER JOIN sys_user_role ur ON ur.role_id = r.role_id
		WHERE ur.user_id = ? AND r.status = '0' AND r.del_flag = '0'
	`, userID).Scan(&roleObjs).Error; err != nil {
		return nil, err
	}
	if roleObjs == nil {
		roleObjs = []basemodel.SysRole{}
	}

	// 用户的岗位对象
	var postObjs []basemodel.SysPost
	if err := s.DB.Raw(`
		SELECT p.* FROM sys_post p
		INNER JOIN sys_user_post up ON up.post_id = p.post_id
		WHERE up.user_id = ?
	`, userID).Scan(&postObjs).Error; err != nil {
		return nil, err
	}
	if postObjs == nil {
		postObjs = []basemodel.SysPost{}
	}

	roleNames := make([]string, 0, len(roleObjs))
	for _, r := range roleObjs {
		roleNames = append(roleNames, r.RoleName)
	}
	postNames := make([]string, 0, len(postObjs))
	for _, p := range postObjs {
		postNames = append(postNames, p.PostName)
	}

	roleGroup := joinStrings(roleNames, "、")
	postGroup := joinStrings(postNames, "、")

	// 把 dept/posts/roles 放入 user data 中（对齐 NestJS userAllInfo）
	userData := map[string]interface{}{}
	userJSON, err := json.Marshal(user)
	if err != nil {
		return nil, fmt.Errorf("用户数据序列化失败: %w", err)
	}
	if err := json.Unmarshal(userJSON, &userData); err != nil {
		return nil, fmt.Errorf("用户数据解析失败: %w", err)
	}
	if dept != nil {
		var parentDeptID interface{}
		if dept.ParentDeptID != nil && *dept.ParentDeptID != 0 {
			parentDeptID = dept.ParentDeptID
		}
		userData["dept"] = map[string]interface{}{
			"deptId":       dept.DeptID,
			"parentDeptId": parentDeptID,
			"deptName":     dept.DeptName,
			"orderNum":     dept.OrderNum,
			"leader":       dept.Leader,
			"phone":        dept.Phone,
			"email":        dept.Email,
			"status":       dept.Status,
			"delFlag":      dept.DelFlag,
			"mpath":        dept.Mpath,
			"remark":       dept.Remark,
			"createTime":   dept.CreateTime,
			"updateTime":   dept.UpdateTime,
			"createBy":     dept.CreateBy,
			"updateBy":     dept.UpdateBy,
		}
	} else {
		userData["dept"] = nil
	}
	postVOs := make([]map[string]interface{}, 0, len(postObjs))
	for _, p := range postObjs {
		postVOs = append(postVOs, postToUserVO(p))
	}
	roleVOs := make([]map[string]interface{}, 0, len(roleObjs))
	for _, r := range roleObjs {
		roleVOs = append(roleVOs, roleToUserVO(r))
	}
	userData["posts"] = postVOs
	userData["roles"] = roleVOs

	return map[string]interface{}{
		"user":      userData,
		"roleGroup": roleGroup,
		"postGroup": postGroup,
	}, nil
}

// UpdateProfile 更新个人资料
func (s *UserService) UpdateProfile(userID int, data map[string]interface{}) error {
	data["update_time"] = time.Now().UTC()
	return s.DB.Model(&basemodel.SysUser{}).Where("user_id = ?", userID).Updates(data).Error
}

// UpdateSelfPassword 修改自身密码（支持 bcrypt + MD5 双模式）
func (s *UserService) UpdateSelfPassword(userID int, oldPassword, newPassword string) error {
	var user basemodel.SysUser
	if err := s.DB.Where("user_id = ?", userID).First(&user).Error; err != nil {
		return fmt.Errorf("用户不存在")
	}
	if err := utils.CheckBcrypt(oldPassword, user.Password); err != nil {
		return fmt.Errorf("旧密码错误")
	}
	hash, err := utils.HashBcrypt(newPassword)
	if err != nil {
		return fmt.Errorf("密码加密失败")
	}
	if err := s.DB.Model(&basemodel.SysUser{}).Where("user_id = ?", userID).
		Updates(map[string]interface{}{
			"password":    hash,
			"salt":        "",
			"update_time": time.Now().UTC(),
		}).Error; err != nil {
		return err
	}
	return s.invalidateUserSessions(userID, true)
}

// GetAuthRole 获取用户被分配的角色和角色列表
func (s *UserService) GetAuthRole(userID int, tenantID *int) (map[string]interface{}, error) {
	var user basemodel.SysUser
	userQuery := s.DB.Where("user_id = ? AND del_flag = '0'", userID)
	if tenantID != nil {
		userQuery = userQuery.Where("tenant_id = ?", *tenantID)
	}
	if err := userQuery.First(&user).Error; err != nil {
		return nil, err
	}

	// 所有角色
	var allRoles []basemodel.SysRole
	roleQuery := s.DB.Where("del_flag = '0'").Order("role_sort")
	if tenantID != nil {
		roleQuery = roleQuery.Where("tenant_id = ?", *tenantID)
	}
	if err := roleQuery.Find(&allRoles).Error; err != nil {
		return nil, err
	}

	// 用户当前角色 IDs
	var userRoleIDs []int
	if err := s.DB.Raw("SELECT role_id FROM sys_user_role WHERE user_id = ?", userID).Scan(&userRoleIDs).Error; err != nil {
		return nil, err
	}
	userRoleSet := make(map[int]bool)
	for _, id := range userRoleIDs {
		userRoleSet[id] = true
	}

	// 加载 dept（对齐 NestJS getAuthRole 返回 user.dept 对象）
	var deptMap interface{}
	if user.DeptID != nil {
		var dept basemodel.SysDept
		if err := s.DB.Where("dept_id = ? AND del_flag = '0'", *user.DeptID).First(&dept).Error; err == nil {
			var parentDeptID interface{}
			if dept.ParentDeptID != nil && *dept.ParentDeptID != 0 {
				parentDeptID = dept.ParentDeptID
			}
			deptMap = map[string]interface{}{
				"deptId":       dept.DeptID,
				"parentDeptId": parentDeptID,
				"deptName":     dept.DeptName,
				"orderNum":     dept.OrderNum,
				"leader":       dept.Leader,
				"phone":        dept.Phone,
				"email":        dept.Email,
				"status":       dept.Status,
				"delFlag":      dept.DelFlag,
				"mpath":        dept.Mpath,
				"remark":       dept.Remark,
				"createTime":   dept.CreateTime,
				"updateTime":   dept.UpdateTime,
				"createBy":     dept.CreateBy,
				"updateBy":     dept.UpdateBy,
			}
		}
	}

	// 加载用户的 posts/roles 对象（对齐 NestJS getAuthRole 返回 user.posts/user.roles）
	var userPosts []basemodel.SysPost
	if err := s.DB.Raw(`
		SELECT p.* FROM sys_post p
		INNER JOIN sys_user_post up ON up.post_id = p.post_id
		WHERE up.user_id = ?
	`, userID).Scan(&userPosts).Error; err != nil {
		return nil, err
	}
	if userPosts == nil {
		userPosts = []basemodel.SysPost{}
	}
	var userRoles []basemodel.SysRole
	if err := s.DB.Raw(`
		SELECT r.* FROM sys_role r
		INNER JOIN sys_user_role ur ON ur.role_id = r.role_id
		WHERE ur.user_id = ? AND r.del_flag = '0'
	`, userID).Scan(&userRoles).Error; err != nil {
		return nil, err
	}
	if userRoles == nil {
		userRoles = []basemodel.SysRole{}
	}

	// 给每个角色加 flag 标记（对齐 NestJS 只返回有限字段，不含 dataScope/updateBy）
	roleVOs := make([]map[string]interface{}, 0, len(allRoles))
	for _, r := range allRoles {
		vo := roleToAddFormVO(r)
		vo["flag"] = userRoleSet[r.RoleID]
		roleVOs = append(roleVOs, vo)
	}

	// 序列化 user 为 map，注入 dept/posts/roles
	userJSON, err := json.Marshal(user)
	if err != nil {
		return nil, err
	}
	var userData map[string]interface{}
	if err := json.Unmarshal(userJSON, &userData); err != nil {
		return nil, err
	}
	userData["dept"] = deptMap
	postVOs := make([]map[string]interface{}, 0, len(userPosts))
	for _, p := range userPosts {
		postVOs = append(postVOs, postToUserVO(p))
	}
	roleUserVOs := make([]map[string]interface{}, 0, len(userRoles))
	for _, r := range userRoles {
		roleUserVOs = append(roleUserVOs, roleToUserVO(r))
	}
	userData["posts"] = postVOs
	userData["roles"] = roleUserVOs

	return map[string]interface{}{
		"user":  userData,
		"roles": roleVOs,
	}, nil
}

// UpdateAuthRole 给用户分配角色（对齐 NestJS sys_user.service.ts:341-357，校验用户与全部角色均属当前租户）
func (s *UserService) UpdateAuthRole(userID int, roleIDs []int, updateBy string, tenantID *int) error {
	if isSuperAdminUser(userID) {
		return fmt.Errorf("超级管理员账号受保护，不允许该操作")
	}
	if err := s.assertNoSuperAdminRole(roleIDs); err != nil {
		return err
	}
	exists, err := s.UserExistsInTenant(userID, tenantID)
	if err != nil {
		return err
	}
	if !exists {
		return fmt.Errorf("用户不存在或不属于当前租户")
	}

	// 去重并校验全部角色均存在、未删除且属于当前租户（含外租户或无效角色则整体拒绝）
	uniqueRoleIDs := make([]int, 0, len(roleIDs))
	seen := make(map[int]struct{}, len(roleIDs))
	for _, rid := range roleIDs {
		if rid <= 0 {
			continue
		}
		if _, dup := seen[rid]; dup {
			continue
		}
		seen[rid] = struct{}{}
		uniqueRoleIDs = append(uniqueRoleIDs, rid)
	}
	if len(uniqueRoleIDs) > 0 {
		roleQ := s.DB.Model(&basemodel.SysRole{}).
			Where("role_id IN ? AND del_flag = '0'", uniqueRoleIDs)
		if tenantID != nil {
			roleQ = roleQ.Where("tenant_id = ?", *tenantID)
		}
		var matched int64
		if err := roleQ.Count(&matched).Error; err != nil {
			return err
		}
		if matched != int64(len(uniqueRoleIDs)) {
			return fmt.Errorf("存在无效或不属于当前租户的角色")
		}
	}

	err = s.DB.Transaction(func(tx *gorm.DB) error {
		userUpdate := tx.Model(&basemodel.SysUser{}).Where("user_id = ? AND del_flag = '0'", userID)
		if tenantID != nil {
			userUpdate = userUpdate.Where("tenant_id = ?", *tenantID)
		}
		if err := userUpdate.Updates(map[string]interface{}{
			"update_by":   updateBy,
			"update_time": time.Now().UTC(),
		}).Error; err != nil {
			return err
		}
		if err := tx.Exec("DELETE FROM sys_user_role WHERE user_id = ?", userID).Error; err != nil {
			return err
		}
		for _, rid := range uniqueRoleIDs {
			if err := tx.Exec("INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)", userID, rid).Error; err != nil {
				return err
			}
		}
		return nil
	})
	if err != nil {
		return err
	}
	return s.invalidateSecurityCache(userID, true)
}

// roleToUserVO 角色嵌入用户响应时返回完整字段（含 updateTime/updateBy/dataScope）
func roleToUserVO(r basemodel.SysRole) map[string]interface{} {
	return map[string]interface{}{
		"roleId":            r.RoleID,
		"roleName":          r.RoleName,
		"roleKey":           r.RoleKey,
		"roleSort":          r.RoleSort,
		"dataScope":         r.DataScope,
		"menuCheckStrictly": r.MenuCheckStrictly,
		"deptCheckStrictly": r.DeptCheckStrictly,
		"delFlag":           r.DelFlag,
		"status":            r.Status,
		"createTime":        r.CreateTime,
		"updateTime":        r.UpdateTime,
		"createBy":          r.CreateBy,
		"updateBy":          r.UpdateBy,
		"remark":            r.Remark,
	}
}

// roleToAddFormVO 新增用户表单中角色下拉列表的精简 VO（对齐 NestJS getUserInfoForAdd）
func roleToAddFormVO(r basemodel.SysRole) map[string]interface{} {
	return map[string]interface{}{
		"roleId":     r.RoleID,
		"roleName":   r.RoleName,
		"roleKey":    r.RoleKey,
		"roleSort":   r.RoleSort,
		"status":     r.Status,
		"createTime": r.CreateTime,
		"createBy":   r.CreateBy,
		"remark":     r.Remark,
	}
}

// postToUserVO 岗位嵌入用户响应时返回完整字段（含 updateTime/updateBy）
func postToUserVO(p basemodel.SysPost) map[string]interface{} {
	return map[string]interface{}{
		"postId":     p.PostID,
		"postCode":   p.PostCode,
		"postName":   p.PostName,
		"postSort":   p.PostSort,
		"status":     p.Status,
		"createTime": p.CreateTime,
		"updateTime": p.UpdateTime,
		"createBy":   p.CreateBy,
		"updateBy":   p.UpdateBy,
		"remark":     p.Remark,
	}
}

// postToAddFormVO 新增用户表单中岗位下拉列表的精简 VO（对齐 NestJS getUserInfoForAdd）
func postToAddFormVO(p basemodel.SysPost) map[string]interface{} {
	return map[string]interface{}{
		"postId":     p.PostID,
		"postCode":   p.PostCode,
		"postName":   p.PostName,
		"postSort":   p.PostSort,
		"status":     p.Status,
		"createTime": p.CreateTime,
		"createBy":   p.CreateBy,
		"remark":     p.Remark,
	}
}

func joinStrings(ss []string, sep string) string {
	result := ""
	for i, s := range ss {
		if i > 0 {
			result += sep
		}
		result += s
	}
	return result
}

// clearAllUserCache 清除用户所有 Redis 缓存（强制下线 + 清权限缓存）
// 对齐 NestJS sys_user.service.ts:276-289
func (s *UserService) clearAllUserCache(userID int) error {
	ctx := context.Background()
	pipe := rds.Client.Pipeline()
	pipe.Del(ctx, rediskey.AdminName(userID))
	pipe.Del(ctx, rediskey.AdminNickName(userID))
	pipe.Del(ctx, rediskey.AdminDeptID(userID))
	pipe.Del(ctx, rediskey.AdminDeptName(userID))
	pipe.Del(ctx, rediskey.AdminPermissions(userID))
	pipe.Del(ctx, rediskey.AdminRoleKeys(userID))
	pipe.Del(ctx, rediskey.AdminRoles(userID))
	if _, err := pipe.Exec(ctx); err != nil {
		return err
	}
	return clearAdminSessions(ctx, rds.Client, userID)
}

func (s *UserService) invalidateUserSessions(userID int, bumpVersion bool) error {
	ctx := context.Background()
	if err := clearAdminSessions(ctx, rds.Client, userID); err != nil {
		return err
	}
	if bumpVersion {
		if err := bumpAdminVersionIfExists(ctx, userID); err != nil {
			return err
		}
	}
	return nil
}

func (s *UserService) invalidateSecurityCache(userID int, bumpVersion bool) error {
	ctx := context.Background()
	if err := s.invalidateUserSessions(userID, bumpVersion); err != nil {
		return err
	}
	pipe := rds.Client.Pipeline()
	pipe.Del(ctx, rediskey.AdminPermissions(userID))
	pipe.Del(ctx, rediskey.AdminRoleKeys(userID))
	pipe.Del(ctx, rediskey.AdminRoles(userID))
	pipe.Del(ctx, rediskey.AdminDeptID(userID))
	pipe.Del(ctx, rediskey.AdminDeptName(userID))
	if _, err := pipe.Exec(ctx); err != nil {
		return err
	}
	return nil
}

// ClearAllUserCacheBatch 批量清除多个用户的所有缓存（供角色服务在角色权限变更时批量踢人）
func (s *UserService) ClearAllUserCacheBatch(userIDs []int) error {
	for _, uid := range userIDs {
		if err := s.clearAllUserCache(uid); err != nil {
			return err
		}
	}
	return nil
}

// GetUserIDsByRoleID 通过角色 ID 查询该角色下的所有 userId
func (s *UserService) GetUserIDsByRoleID(roleID int) []int {
	var userIDs []int
	if err := s.DB.Raw("SELECT user_id FROM sys_user_role WHERE role_id = ?", roleID).Scan(&userIDs).Error; err != nil {
		return nil
	}
	return userIDs
}

// ImportUsers 批量导入用户。tenantScoped 时落当前租户号并校验导入行 deptId 归属本租户
// 对齐 NestJS insert：不再硬编码 deptId=1（新租户无此部门，留空不挂部门）
func (s *UserService) ImportUsers(rows []dto.ImportedUserRow, operator string, tenantID int, tenantScoped bool) (int, error) {
	createdCount := 0

	err := s.DB.Transaction(func(tx *gorm.DB) error {
		for _, row := range rows {
			if strings.TrimSpace(row.UserName) == "" || strings.TrimSpace(row.NickName) == "" || strings.TrimSpace(row.Password) == "" {
				return fmt.Errorf("用户账号、用户昵称、用户密码不能为空")
			}

			status := row.Status
			if status == "" {
				status = "0"
			}

			var existing basemodel.SysUser
			err := tx.Where("user_name = ? AND del_flag = '0'", row.UserName).First(&existing).Error
			if err == nil {
				return fmt.Errorf("用户账号已存在，请检查")
			}
			if err != gorm.ErrRecordNotFound {
				return err
			}

			hash, hashErr := utils.HashBcrypt(row.Password)
			if hashErr != nil {
				return fmt.Errorf("密码加密失败")
			}
			// 导入行带 deptId 时校验归属（对齐 NestJS resolveDept），否则留空
			var deptID *int
			if row.DeptID != nil {
				q := tx.Model(&basemodel.SysDept{}).Where("dept_id = ? AND del_flag = '0'", *row.DeptID)
				if tenantScoped {
					q = q.Where("tenant_id = ?", tenantID)
				}
				var cnt int64
				if e := q.Count(&cnt).Error; e != nil {
					return e
				}
				if cnt == 0 {
					return fmt.Errorf("部门不存在或不属于当前租户")
				}
				deptID = row.DeptID
			}
			user := basemodel.SysUser{
				DeptID:      deptID,
				UserName:    row.UserName,
				NickName:    row.NickName,
				Phonenumber: row.Phonenumber,
				Password:    hash,
				Salt:        "",
				Status:      status,
			}
			user.CreateBy = operator
			user.UpdateBy = operator
			if tenantScoped {
				user.TenantID = tenantID
			}
			if createErr := tx.Create(&user).Error; createErr != nil {
				return createErr
			}
			createdCount++
		}
		return nil
	})
	return createdCount, err
}
