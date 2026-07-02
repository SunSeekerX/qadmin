package service

import (
	"fmt"
	"time"

	"gorm.io/gorm"

	"server_go/internal/base/dto"
	basemodel "server_go/internal/base/model"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

type RoleService struct {
	DB      *gorm.DB
	UserSvc *UserService
	DeptSvc *DeptService
}

func NewRoleService(db *gorm.DB) *RoleService {
	return &RoleService{DB: db}
}

// SetUserService 注入 UserService（避免循环依赖，在 routes.go 中调用）
func (s *RoleService) SetUserService(userSvc *UserService) {
	s.UserSvc = userSvc
}

// clearAffectedUsers 清除角色下所有用户的缓存（踢下线）
func (s *RoleService) clearAffectedUsers(roleID int) error {
	if s.UserSvc == nil {
		return nil
	}
	userIDs := s.UserSvc.GetUserIDsByRoleID(roleID)
	return s.UserSvc.ClearAllUserCacheBatch(userIDs)
}

func (s *RoleService) List(req dto.RoleListReq) ([]basemodel.SysRole, int64, error) {
	var roles []basemodel.SysRole
	var total int64
	q := s.DB.Where("del_flag = '0'")
	if req.TenantID != nil {
		q = q.Where("tenant_id = ?", *req.TenantID)
	}
	if req.RoleName != "" {
		q = q.Where("role_name LIKE ?", "%"+req.RoleName+"%")
	}
	if req.RoleKey != "" {
		q = q.Where("role_key LIKE ?", "%"+req.RoleKey+"%")
	}
	if req.Status != "" {
		q = q.Where("status = ?", req.Status)
	}
	if b, ok := utils.BizBeginToUtc(req.BeginTime); ok {
		q = q.Where("create_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(req.EndTime); ok {
		q = q.Where("create_time < ?", e)
	}
	if err := q.Model(&basemodel.SysRole{}).Count(&total).Error; err != nil {
		return nil, 0, err
	}
	offset := (req.PageNum - 1) * req.PageSize
	err := q.Offset(offset).Limit(req.PageSize).Order("role_sort").Find(&roles).Error
	return roles, total, err
}

func (s *RoleService) GetByID(roleID int) (*basemodel.SysRole, error) {
	var role basemodel.SysRole
	err := s.DB.Where("role_id = ?", roleID).First(&role).Error
	return &role, err
}

// RoleExistsInTenant 角色是否存在且属于当前租户（tenantID=nil 不限租户），对齐 NestJS findById 租户校验
func (s *RoleService) RoleExistsInTenant(roleID int, tenantID *int) (bool, error) {
	q := s.DB.Model(&basemodel.SysRole{}).Where("role_id = ? AND del_flag = '0'", roleID)
	if tenantID != nil {
		q = q.Where("tenant_id = ?", *tenantID)
	}
	var count int64
	err := q.Count(&count).Error
	return count > 0, err
}

// RoleKeyExists roleKey 在租户内是否已存在（excludeID>0 排除自身，对齐 NestJS findByRoleKey）
func (s *RoleService) RoleKeyExists(roleKey string, excludeID int, tenantID *int) (bool, error) {
	q := s.DB.Model(&basemodel.SysRole{}).Where("role_key = ? AND del_flag = '0'", roleKey)
	if tenantID != nil {
		q = q.Where("tenant_id = ?", *tenantID)
	}
	if excludeID > 0 {
		q = q.Where("role_id != ?", excludeID)
	}
	var count int64
	err := q.Count(&count).Error
	return count > 0, err
}

// CreateWithMenus 在一个事务里创建角色并写菜单关联
func (s *RoleService) CreateWithMenus(role *basemodel.SysRole, menuIDs []int) error {
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		now := time.Now().UTC()
		role.CreateTime = types.FlexTime{now}
		role.UpdateTime = types.FlexTime{now}
		if err := tx.Create(role).Error; err != nil {
			return err
		}
		for _, mid := range menuIDs {
			if err := tx.Exec("INSERT INTO sys_role_menu (role_id, menu_id) VALUES (?, ?)", role.RoleID, mid).Error; err != nil {
				return err
			}
		}
		return nil
	})
	return err
}

// isSuperAdminRole 超级管理员角色(role_key='admin' 或 role_id=1)是权限锚点，禁止修改/删除
func (s *RoleService) isSuperAdminRole(roleID int) bool {
	var role basemodel.SysRole
	if err := s.DB.Select("role_id", "role_key").Where("role_id = ?", roleID).First(&role).Error; err != nil {
		return false
	}
	return role.RoleKey == "admin" || role.RoleID == 1
}

func (s *RoleService) Update(role *basemodel.SysRole) error {
	if s.isSuperAdminRole(role.RoleID) {
		return fmt.Errorf("超级管理员角色受保护，不允许修改或删除")
	}
	updates := map[string]interface{}{
		"role_name":           role.RoleName,
		"role_key":            role.RoleKey,
		"role_sort":           role.RoleSort,
		"status":              role.Status,
		"menu_check_strictly": role.MenuCheckStrictly,
		"dept_check_strictly": role.DeptCheckStrictly,
		"remark":              role.Remark,
		"update_by":           role.UpdateBy,
		"update_time":         time.Now().UTC(),
	}
	if err := s.DB.Model(&basemodel.SysRole{}).Where("role_id = ?", role.RoleID).Updates(updates).Error; err != nil {
		return err
	}
	return s.clearAffectedUsers(role.RoleID)
}

// UpdateWithMenus 在一个事务里更新角色并重写菜单关联
func (s *RoleService) UpdateWithMenus(role *basemodel.SysRole, menuIDs []int) error {
	if s.isSuperAdminRole(role.RoleID) {
		return fmt.Errorf("超级管理员角色受保护，不允许修改或删除")
	}
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		updates := map[string]interface{}{
			"role_name":           role.RoleName,
			"role_key":            role.RoleKey,
			"role_sort":           role.RoleSort,
			"status":              role.Status,
			"menu_check_strictly": role.MenuCheckStrictly,
			"dept_check_strictly": role.DeptCheckStrictly,
			"remark":              role.Remark,
			"update_by":           role.UpdateBy,
			"update_time":         time.Now().UTC(),
		}
		if err := tx.Model(&basemodel.SysRole{}).Where("role_id = ?", role.RoleID).Updates(updates).Error; err != nil {
			return err
		}
		if err := tx.Exec("DELETE FROM sys_role_menu WHERE role_id = ?", role.RoleID).Error; err != nil {
			return err
		}
		for _, mid := range menuIDs {
			if err := tx.Exec("INSERT INTO sys_role_menu (role_id, menu_id) VALUES (?, ?)", role.RoleID, mid).Error; err != nil {
				return err
			}
		}
		return nil
	})
	if err != nil {
		return err
	}
	return s.clearAffectedUsers(role.RoleID)
}

func (s *RoleService) Delete(roleIDs []int, updateBy string, tenantID *int) error {
	for _, rid := range roleIDs {
		if s.isSuperAdminRole(rid) {
			return fmt.Errorf("超级管理员角色受保护，不允许修改或删除")
		}
	}
	q := s.DB.Model(&basemodel.SysRole{}).Where("role_id IN ?", roleIDs)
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
	// 删除角色后清除受影响用户缓存
	for _, rid := range roleIDs {
		if err := s.clearAffectedUsers(rid); err != nil {
			return err
		}
	}
	return nil
}

// SetRoleMenus 设置角色菜单权限
func (s *RoleService) SetRoleMenus(roleID int, menuIDs []int) error {
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Exec("DELETE FROM sys_role_menu WHERE role_id = ?", roleID).Error; err != nil {
			return err
		}
		for _, mid := range menuIDs {
			if err := tx.Exec("INSERT INTO sys_role_menu (role_id, menu_id) VALUES (?, ?)", roleID, mid).Error; err != nil {
				return err
			}
		}
		return nil
	})
	if err != nil {
		return err
	}
	return s.clearAffectedUsers(roleID)
}

// UpdateDataScope 更新角色数据权限
func (s *RoleService) UpdateDataScope(roleID int, dataScope string, deptIDs []int, updateBy string) error {
	if s.isSuperAdminRole(roleID) {
		return fmt.Errorf("超级管理员角色受保护，不允许修改或删除")
	}
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Model(&basemodel.SysRole{}).Where("role_id = ?", roleID).Updates(map[string]interface{}{
			"data_scope":  dataScope,
			"update_by":   updateBy,
			"update_time": time.Now().UTC(),
		}).Error; err != nil {
			return err
		}
		if err := tx.Exec("DELETE FROM sys_role_dept WHERE role_id = ?", roleID).Error; err != nil {
			return err
		}
		for _, did := range deptIDs {
			if err := tx.Exec("INSERT INTO sys_role_dept (role_id, dept_id) VALUES (?, ?)", roleID, did).Error; err != nil {
				return err
			}
		}
		return nil
	})
	if err != nil {
		return err
	}
	return s.clearAffectedUsers(roleID)
}

// ChangeStatus 修改角色状态
func (s *RoleService) ChangeStatus(roleID int, status, updateBy string) error {
	if s.isSuperAdminRole(roleID) {
		return fmt.Errorf("超级管理员角色受保护，不允许修改或删除")
	}
	if err := s.DB.Model(&basemodel.SysRole{}).Where("role_id = ?", roleID).
		Updates(map[string]interface{}{
			"status":      status,
			"update_by":   updateBy,
			"update_time": time.Now().UTC(),
		}).Error; err != nil {
		return err
	}
	// 对齐 NestJS：只有停用角色时才踢相关用户下线
	if status == "1" {
		return s.clearAffectedUsers(roleID)
	}
	return nil
}

// AllocatedUserList 查询角色下已分配的用户
func (s *RoleService) AllocatedUserList(roleID int, userName, phonenumber string, pageNum, pageSize int) ([]basemodel.SysUser, int64, error) {
	var users []basemodel.SysUser
	var total int64
	q := s.DB.Table("sys_user u").
		Joins("INNER JOIN sys_user_role ur ON ur.user_id = u.user_id").
		Where("ur.role_id = ? AND u.del_flag = '0'", roleID)
	if userName != "" {
		q = q.Where("u.user_name LIKE ?", "%"+userName+"%")
	}
	if phonenumber != "" {
		q = q.Where("u.phonenumber LIKE ?", "%"+phonenumber+"%")
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Select("u.*").Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&users).Error
	return users, total, err
}

// UnallocatedUserList 查询角色下未分配的用户
func (s *RoleService) UnallocatedUserList(roleID int, userName, phonenumber string, pageNum, pageSize int) ([]basemodel.SysUser, int64, error) {
	var users []basemodel.SysUser
	var total int64
	q := s.DB.Table("sys_user u").
		Where("u.del_flag = '0' AND u.user_id NOT IN (SELECT user_id FROM sys_user_role WHERE role_id = ?)", roleID)
	if userName != "" {
		q = q.Where("u.user_name LIKE ?", "%"+userName+"%")
	}
	if phonenumber != "" {
		q = q.Where("u.phonenumber LIKE ?", "%"+phonenumber+"%")
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Select("u.*").Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&users).Error
	return users, total, err
}

// CancelAuthUser 取消用户角色授权
func (s *RoleService) CancelAuthUser(roleID int, userIDs []int) error {
	if s.isSuperAdminRole(roleID) {
		return fmt.Errorf("超级管理员角色成员受保护，不允许变更")
	}
	if err := s.DB.Exec("DELETE FROM sys_user_role WHERE role_id = ? AND user_id IN ?", roleID, userIDs).Error; err != nil {
		return err
	}
	// 取消授权后清除受影响用户缓存
	if s.UserSvc != nil {
		return s.UserSvc.ClearAllUserCacheBatch(userIDs)
	}
	return nil
}

// SelectAllAuthUser 给角色批量分配用户
func (s *RoleService) SelectAllAuthUser(roleID int, userIDs []int) error {
	if s.isSuperAdminRole(roleID) {
		return fmt.Errorf("超级管理员角色成员受保护，不允许变更")
	}
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		for _, uid := range userIDs {
			if err := tx.Exec("INSERT IGNORE INTO sys_user_role (user_id, role_id) VALUES (?, ?)", uid, roleID).Error; err != nil {
				return err
			}
		}
		return nil
	})
	if err != nil {
		return err
	}
	// 分配角色后清除受影响用户缓存
	if s.UserSvc != nil {
		return s.UserSvc.ClearAllUserCacheBatch(userIDs)
	}
	return nil
}

// RoleMenuTreeselect 获取角色菜单树
func (s *RoleService) RoleMenuTreeselect(roleID int) (map[string]interface{}, error) {
	var checkedKeys []int
	if err := s.DB.Raw(`
		SELECT rm.menu_id FROM sys_role_menu rm
		INNER JOIN sys_menu m ON m.menu_id = rm.menu_id
		WHERE rm.role_id = ?
	`, roleID).Scan(&checkedKeys).Error; err != nil {
		return nil, err
	}

	return map[string]interface{}{
		"checkedKeys": checkedKeys,
	}, nil
}
