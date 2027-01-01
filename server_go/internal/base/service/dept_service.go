package service

import (
	"fmt"
	"strconv"
	"strings"
	"time"

	"gorm.io/gorm"

	basemodel "server_go/internal/base/model"
	"server_go/pkg/types"
)

// ========== DeptService ==========

type DeptService struct {
	DB      *gorm.DB
	UserSvc *UserService
}

func NewDeptService(db *gorm.DB) *DeptService {
	return &DeptService{DB: db}
}

// clearDeptUserCache 清除该部门及子部门下所有用户的权限缓存（对齐 NestJS clearDeptUserCache）
func (s *DeptService) clearDeptUserCache(deptID int) error {
	if s.UserSvc == nil {
		return nil
	}
	var userIDs []int
	if err := s.DB.Raw("SELECT u.user_id FROM sys_user u INNER JOIN sys_dept d ON u.dept_dept_id = d.dept_id WHERE u.del_flag = '0' AND concat('.',d.mpath) LIKE ?",
		"%."+strconv.Itoa(deptID)+".%").Scan(&userIDs).Error; err != nil {
		return err
	}
	for _, uid := range userIDs {
		if err := s.UserSvc.clearAllUserCache(uid); err != nil {
			return err
		}
	}
	return nil
}

// List 部门列表；tenantID 非 nil 时按租户过滤（由 handler 从请求上下文注入），对齐 NestJS 租户隔离
func (s *DeptService) List(deptName, status string, tenantID *int) ([]map[string]interface{}, error) {
	q := s.DB.Table("sys_dept").
		Select("dept_id AS deptId, dept_name AS deptName, order_num AS orderNum, status, CAST(ifnull(parent_dept_id,0) AS CHAR) AS parentId, create_time AS createTime").
		Where("del_flag = '0'")
	if tenantID != nil {
		q = q.Where("tenant_id = ?", *tenantID)
	}
	if deptName != "" {
		q = q.Where("dept_name LIKE ?", "%"+deptName+"%")
	}
	if status != "" {
		q = q.Where("status = ?", status)
	}
	var results []map[string]interface{}
	err := q.Order("order_num ASC, create_time ASC").Find(&results).Error
	return results, err
}

// GetByID 部门详情；tenantID 非 nil 时按租户过滤（防跨租户读，对齐 NestJS findById tenantWhere）
func (s *DeptService) GetByID(deptID int, tenantID *int) (map[string]interface{}, error) {
	var result map[string]interface{}
	q := s.DB.Table("sys_dept").
		Select("dept_id AS deptId, dept_name AS deptName, order_num AS orderNum, status, leader, phone, email, CAST(ifnull(parent_dept_id,0) AS CHAR) AS parentId, create_time AS createTime").
		Where("del_flag = '0' AND dept_id = ?", deptID)
	if tenantID != nil {
		q = q.Where("tenant_id = ?", *tenantID)
	}
	err := q.Take(&result).Error
	return result, err
}

// AddOrUpdate 新增/编辑部门；tenantID 非 nil 时新增落租户号、编辑按租户过滤（防跨租户改），对齐 NestJS 租户隔离
func (s *DeptService) AddOrUpdate(parentId, deptId int, deptName, leader, phone, email, status, createBy, updateBy string, orderNum int, tenantID *int) error {
	now := time.Now().UTC()
	var parentMpath string
	if parentId > 0 {
		var parentDept basemodel.SysDept
		pq := s.DB.Where("dept_id = ?", parentId)
		if tenantID != nil {
			pq = pq.Where("tenant_id = ?", *tenantID) // 父部门也按租户过滤（防挂到他租户部门下）
		}
		if err := pq.First(&parentDept).Error; err != nil {
			return fmt.Errorf("父部门不存在")
		}
		parentMpath = parentDept.Mpath
	}
	isUpdate := deptId > 0
	if isUpdate && parentId > 0 {
		if strings.Contains("."+parentMpath, "."+strconv.Itoa(deptId)+".") {
			return fmt.Errorf("不能将部门挂载到自身或其子部门下")
		}
	}
	err := s.DB.Transaction(func(tx *gorm.DB) error {
		var oldMpath string
		if isUpdate {
			// 编辑前校验部门归属当前租户（防跨租户改）
			if tenantID != nil {
				var ownCnt int64
				if err := tx.Model(&basemodel.SysDept{}).Where("dept_id = ? AND tenant_id = ?", deptId, *tenantID).Count(&ownCnt).Error; err != nil {
					return err
				}
				if ownCnt == 0 {
					return fmt.Errorf("部门不存在或不属于当前租户")
				}
			}
			if err := tx.Table("sys_dept").Select("mpath").Where("dept_id = ?", deptId).Take(&oldMpath).Error; err != nil {
				return fmt.Errorf("读取部门 mpath 失败: %w", err)
			}
			var parentDeptVal interface{}
			if parentId > 0 {
				parentDeptVal = parentId
			}
			if err := tx.Table("sys_dept").Where("dept_id = ?", deptId).Updates(map[string]interface{}{
				"dept_name":      deptName,
				"parent_dept_id": parentDeptVal,
				"order_num":      orderNum,
				"leader":         leader,
				"phone":          phone,
				"email":          email,
				"status":         status,
				"update_by":      updateBy,
				"update_time":    now,
			}).Error; err != nil {
				return fmt.Errorf("更��部门失败: %w", err)
			}
			newMpath := parentMpath + strconv.Itoa(deptId) + "."
			if oldMpath != newMpath {
				if err := tx.Table("sys_dept").Where("dept_id = ?", deptId).Update("mpath", newMpath).Error; err != nil {
					return fmt.Errorf("更新 mpath 失败: %w", err)
				}
				if oldMpath != "" {
					// 精确前缀替换（禁止 REPLACE 全局子串替换，防 1.21. 被误改为 9.1.29.1.）
					if err := tx.Exec("UPDATE sys_dept SET mpath = CONCAT(?, SUBSTRING(mpath, CHAR_LENGTH(?) + 1)) WHERE mpath LIKE ? AND dept_id != ?",
						newMpath, oldMpath, oldMpath+"%", deptId).Error; err != nil {
						return fmt.Errorf("级联更新子部门 mpath 失败: %w", err)
					}
				}
			}
		} else {
			var pDeptId *int
			if parentId > 0 {
				pDeptId = &parentId
			}
			dept := basemodel.SysDept{
				ParentDeptID: pDeptId,
				DeptName:     deptName,
				OrderNum:     orderNum,
				Leader:       leader,
				Phone:        phone,
				Email:        email,
				Status:       status,
			}
			dept.CreateBy = createBy
			dept.UpdateBy = updateBy
			dept.CreateTime = types.FlexTime{now}
			dept.UpdateTime = types.FlexTime{now}
			if tenantID != nil {
				dept.TenantID = *tenantID // 新增落当前租户号（对齐 NestJS TenantBaseEntity）
			}
			if err := tx.Create(&dept).Error; err != nil {
				return err
			}
			newMpath := parentMpath + strconv.Itoa(dept.DeptID) + "."
			if err := tx.Table("sys_dept").Where("dept_id = ?", dept.DeptID).Update("mpath", newMpath).Error; err != nil {
				return fmt.Errorf("设置新部门 mpath 失败: %w", err)
			}
		}
		return nil
	})
	if err != nil {
		return err
	}
	if isUpdate && status == "1" {
		if err := s.clearDeptUserCache(deptId); err != nil {
			return err
		}
	}
	return nil
}

func (s *DeptService) Delete(deptID int, updateBy string, tenantID *int) error {
	var childCount int64
	cq := s.DB.Model(&basemodel.SysDept{}).Where("parent_dept_id = ? AND del_flag = '0'", deptID)
	if tenantID != nil {
		cq = cq.Where("tenant_id = ?", *tenantID)
	}
	if err := cq.Count(&childCount).Error; err != nil {
		return err
	}
	if childCount > 0 {
		return fmt.Errorf("存在子部门,不允许删除")
	}
	q := s.DB.Table("sys_dept").Where("dept_id = ?", deptID)
	if tenantID != nil {
		q = q.Where("tenant_id = ?", *tenantID) // 防跨租户删（对齐 NestJS）
	}
	if err := q.Updates(map[string]interface{}{
		"del_flag":    "2",
		"update_by":   updateBy,
		"update_time": time.Now().UTC(),
	}).Error; err != nil {
		return err
	}
	if err := s.clearDeptUserCache(deptID); err != nil {
		return err
	}
	return nil
}

// DeptTreeselect 部门树（用于下拉选择，不带数据权限过滤，按租户隔离）
func (s *DeptService) DeptTreeselect(tenantID *int) ([]*TreeNode, error) {
	return s.DeptTreeselectFiltered("", tenantID)
}

// DeptTreeselectFiltered 部门树（带数据权限与租户过滤，对齐 NestJS treeselectByOrg: innerJoin sys_user + applyTenant）
func (s *DeptService) DeptTreeselectFiltered(dataScope string, tenantID *int) ([]*TreeNode, error) {
	var depts []struct {
		DeptID   int    `gorm:"column:dept_id"`
		DeptName string `gorm:"column:dept_name"`
		ParentID int    `gorm:"column:parent_dept_id"`
	}
	q := s.DB.Table("sys_dept AS dept").
		Joins("INNER JOIN sys_user AS user ON dept.create_by = user.user_name").
		Select("dept.dept_id, dept.dept_name, dept.parent_dept_id").
		Where("dept.del_flag = '0'")
	if tenantID != nil {
		q = q.Where("dept.tenant_id = ?", *tenantID)
	}
	if dataScope != "" {
		q = q.Where(dataScope)
	}
	if err := q.Group("dept.dept_id").Order("dept.parent_dept_id, dept.order_num").Find(&depts).Error; err != nil {
		return nil, err
	}

	nodes := make([]*TreeNode, 0, len(depts))
	for _, d := range depts {
		nodes = append(nodes, &TreeNode{
			ID:       d.DeptID,
			Label:    d.DeptName,
			ParentID: treeParentPtr(d.ParentID),
		})
	}
	return buildTree(nodes, 0), nil
}

// ListExclude 查询排除自身及子部门的部门列表（对齐 NestJS outList + applyTenant）
func (s *DeptService) ListExclude(deptID int, tenantID *int) ([]map[string]interface{}, error) {
	var results []map[string]interface{}
	q := s.DB.Table("sys_dept").
		Select("dept_id AS deptId, dept_name AS deptName, order_num AS orderNum, status, CAST(ifnull(parent_dept_id,0) AS CHAR) AS parentId, create_time AS createTime").
		Where("del_flag = '0'").
		Where("concat('.',mpath) NOT LIKE ?", "%."+strconv.Itoa(deptID)+".%")
	if tenantID != nil {
		q = q.Where("tenant_id = ?", *tenantID)
	}
	err := q.Find(&results).Error
	return results, err
}

func (s *DeptService) FindChildsByParentID(parentID int, tenantID *int) ([]basemodel.SysDept, error) {
	var list []basemodel.SysDept
	q := s.DB.Where("del_flag = '0' AND parent_dept_id = ?", parentID)
	if tenantID != nil {
		q = q.Where("tenant_id = ?", *tenantID)
	}
	err := q.Find(&list).Error
	return list, err
}

// ListByIdArrFilter 通过 id 数组查询，只取最深节点
// 对齐 NestJS sys_dept.service.ts:222 — 过滤掉"在 deptIdArr 中有后代"的条目
func (s *DeptService) ListByIdArrFilter(deptIdArr []int) ([]int, error) {
	if len(deptIdArr) == 0 {
		return deptIdArr, nil
	}
	var result []int
	if err := s.DB.Raw(`
		SELECT d.dept_id FROM sys_dept d
		WHERE d.del_flag = '0' AND d.dept_id IN ?
		AND NOT EXISTS (
			SELECT 1 FROM sys_dept d2
			WHERE d2.del_flag = '0' AND d2.dept_id != d.dept_id
			AND d2.dept_id IN ?
			AND CONCAT('.', d2.mpath) LIKE CONCAT('%.', d.dept_id, '.%')
		)
	`, deptIdArr, deptIdArr).Scan(&result).Error; err != nil {
		return nil, err
	}
	return result, nil
}

// DeptTreeByRoleID 获取角色的部门权限树（按租户隔离，对齐 NestJS treeselect + getCheckedKeys）
func (s *DeptService) DeptTreeByRoleID(roleID int, tenantID *int) (map[string]interface{}, error) {
	tree, err := s.DeptTreeselect(tenantID)
	if err != nil {
		return nil, err
	}
	if tree == nil {
		tree = []*TreeNode{}
	}

	var checkedKeys []int
	cq := s.DB.Table("sys_dept AS d").
		Select("d.dept_id").
		Joins("INNER JOIN sys_role_dept rd ON rd.dept_id = d.dept_id").
		Where("rd.role_id = ? AND d.del_flag = '0'", roleID)
	if tenantID != nil {
		cq = cq.Where("d.tenant_id = ?", *tenantID)
	}
	if err := cq.Scan(&checkedKeys).Error; err != nil {
		return nil, err
	}
	if checkedKeys == nil {
		checkedKeys = []int{}
	}

	return map[string]interface{}{
		"depts":       tree,
		"checkedKeys": checkedKeys,
	}, nil
}

// TreeNode 和 buildTree 定义在 menu_service.go 中，同包共用

