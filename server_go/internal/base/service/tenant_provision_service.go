package service

import (
	"time"

	"gorm.io/gorm"

	basemodel "server_go/internal/base/model"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

// MakeCreateTenantAdmin 返回建租户管理员的回调：在调用方事务 tx 内建 tenant_admin 角色+管理员用户，返回用户 ID
// 对齐 NestJS createTenant 的第 2 步；tenant_id 显式落库（租户隔离列）
func MakeCreateTenantAdmin() func(tx *gorm.DB, tenantID int, username, password, createBy string, menuIDs []int) (int, error) {
	return func(tx *gorm.DB, tenantID int, username, password, createBy string, menuIDs []int) (int, error) {
		now := time.Now().UTC()
		role := basemodel.SysRole{
			RoleName:          "租户管理员",
			RoleKey:           "tenant_admin", // 非 admin：避免登录态 *:*:* 全局旁路，权限限定本租户套餐菜单
			RoleSort:          0,
			DataScope:         "1",
			MenuCheckStrictly: true,
			DeptCheckStrictly: true,
			Status:            "0",
			DelFlag:           "0",
			TenantID:          tenantID,
		}
		role.CreateBy, role.UpdateBy = createBy, createBy
		role.CreateTime = types.FlexTime{Time: now}
		role.UpdateTime = types.FlexTime{Time: now}
		if err := tx.Create(&role).Error; err != nil {
			return 0, err
		}
		for _, mid := range menuIDs {
			if err := tx.Exec("INSERT INTO sys_role_menu (role_id, menu_id) VALUES (?, ?)", role.RoleID, mid).Error; err != nil {
				return 0, err
			}
		}
		salt := ""
		hashed, err := utils.HashBcrypt(password)
		if err != nil {
			return 0, err
		}
		user := basemodel.SysUser{
			UserName: username,
			NickName: username,
			Password: hashed,
			Salt:     salt,
			Status:   "0",
			DelFlag:  "0",
			TenantID: tenantID,
		}
		user.CreateBy, user.UpdateBy = createBy, createBy
		user.CreateTime = types.FlexTime{Time: now}
		user.UpdateTime = types.FlexTime{Time: now}
		if err := tx.Create(&user).Error; err != nil {
			return 0, err
		}
		if err := tx.Exec("INSERT INTO sys_user_role (user_id, role_id) VALUES (?, ?)", user.UserID, role.RoleID).Error; err != nil {
			return 0, err
		}
		return user.UserID, nil
	}
}

// MakeUpdateTenantRoleMenu 返回套餐菜单变更时级联更新某租户角色权限的回调
// 对齐 NestJS updateTenantRoleMenu：tenant_admin 角色替换为套餐菜单，其他角色取交集
func MakeUpdateTenantRoleMenu(db *gorm.DB) func(tenantID int, menuIDs []int) error {
	return func(tenantID int, menuIDs []int) error {
		allowed := make(map[int]bool, len(menuIDs))
		for _, m := range menuIDs {
			allowed[m] = true
		}
		var roles []basemodel.SysRole
		if err := db.Where("tenant_id = ? AND del_flag = '0'", tenantID).Find(&roles).Error; err != nil {
			return err
		}
		return db.Transaction(func(tx *gorm.DB) error {
			for _, role := range roles {
				var newMenus []int
				if role.RoleKey == "tenant_admin" {
					newMenus = menuIDs
				} else {
					// 其他角色：保留与套餐菜单的交集
					var existing []int
					if err := tx.Raw("SELECT menu_id FROM sys_role_menu WHERE role_id = ?", role.RoleID).Scan(&existing).Error; err != nil {
						return err
					}
					for _, m := range existing {
						if allowed[m] {
							newMenus = append(newMenus, m)
						}
					}
				}
				if err := tx.Exec("DELETE FROM sys_role_menu WHERE role_id = ?", role.RoleID).Error; err != nil {
					return err
				}
				for _, m := range newMenus {
					if err := tx.Exec("INSERT INTO sys_role_menu (role_id, menu_id) VALUES (?, ?)", role.RoleID, m).Error; err != nil {
						return err
					}
				}
				if err := tx.Model(&basemodel.SysRole{}).Where("role_id = ?", role.RoleID).
					Update("update_time", time.Now().UTC()).Error; err != nil {
					return err
				}
			}
			return nil
		})
	}
}
