package service

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"strconv"
	"strings"
	"time"

	"gorm.io/gorm"
	"gorm.io/gorm/clause"

	"server_go/internal/base/dto"
	basemodel "server_go/internal/base/model"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/types"
	"server_go/pkg/utils"
)

var dictLog = logger.Named("DictService")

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
			if err := tx.Table("sys_dept").Where("dept_id = ?", deptId).Updates(map[string]interface{}{
				"dept_name":      deptName,
				"parent_dept_id": parentId,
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
					if err := tx.Exec("UPDATE sys_dept SET mpath = REPLACE(mpath, ?, ?) WHERE mpath LIKE ? AND dept_id != ?",
						oldMpath, newMpath, oldMpath+"%", deptId).Error; err != nil {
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
	if err := s.DB.Model(&basemodel.SysDept{}).Where("parent_dept_id = ? AND del_flag = '0'", deptID).Count(&childCount).Error; err != nil {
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

// DeptTreeselect 部门树（用于下拉选择，不带数据权限过滤）
func (s *DeptService) DeptTreeselect() ([]*TreeNode, error) {
	return s.DeptTreeselectFiltered("")
}

// DeptTreeselectFiltered 部门树（带数据权限过滤，对齐 NestJS treeselectByOrg: innerJoin sys_user）
func (s *DeptService) DeptTreeselectFiltered(dataScope string) ([]*TreeNode, error) {
	var depts []struct {
		DeptID   int    `gorm:"column:dept_id"`
		DeptName string `gorm:"column:dept_name"`
		ParentID int    `gorm:"column:parent_dept_id"`
	}
	q := s.DB.Table("sys_dept AS dept").
		Joins("INNER JOIN sys_user AS user ON dept.create_by = user.user_name").
		Select("dept.dept_id, dept.dept_name, dept.parent_dept_id").
		Where("dept.del_flag = '0'")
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

// ListExclude 查询排除自身及子部门的部门列表（对齐 NestJS outList）
func (s *DeptService) ListExclude(deptID int) ([]map[string]interface{}, error) {
	var results []map[string]interface{}
	err := s.DB.Table("sys_dept").
		Select("dept_id AS deptId, dept_name AS deptName, order_num AS orderNum, status, CAST(ifnull(parent_dept_id,0) AS CHAR) AS parentId, create_time AS createTime").
		Where("del_flag = '0'").
		Where("concat('.',mpath) NOT LIKE ?", "%."+strconv.Itoa(deptID)+".%").
		Find(&results).Error
	return results, err
}

func (s *DeptService) FindChildsByParentID(parentID int) ([]basemodel.SysDept, error) {
	var list []basemodel.SysDept
	err := s.DB.Where("del_flag = '0' AND parent_dept_id = ?", parentID).Find(&list).Error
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

// DeptTreeByRoleID 获取角色的部门权限树
func (s *DeptService) DeptTreeByRoleID(roleID int) (map[string]interface{}, error) {
	tree, err := s.DeptTreeselect()
	if err != nil {
		return nil, err
	}
	if tree == nil {
		tree = []*TreeNode{}
	}

	var checkedKeys []int
	if err := s.DB.Raw(`
		SELECT d.dept_id FROM sys_dept d
		INNER JOIN sys_role_dept rd ON rd.dept_id = d.dept_id
		WHERE rd.role_id = ? AND d.del_flag = '0'
	`, roleID).Scan(&checkedKeys).Error; err != nil {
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

// ========== DictService ==========

type DictService struct {
	DB *gorm.DB
}

func NewDictService(db *gorm.DB) *DictService {
	return &DictService{DB: db}
}

func (s *DictService) ListTypes(dictName, dictType, status, beginTime, endTime string, pageNum, pageSize int) ([]basemodel.SysDictType, int64, error) {
	var list []basemodel.SysDictType
	var total int64
	q := s.DB.Model(&basemodel.SysDictType{})
	if dictName != "" {
		q = q.Where("dict_name LIKE ?", "%"+dictName+"%")
	}
	if dictType != "" {
		q = q.Where("dict_type LIKE ?", "%"+dictType+"%")
	}
	if status != "" {
		q = q.Where("status = ?", status)
	}
	if b, ok := utils.BizBeginToUtc(beginTime); ok {
		q = q.Where("create_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(endTime); ok {
		q = q.Where("create_time < ?", e)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error
	return list, total, err
}

// 共享版本只阻止在途旧读回填，已缓存的其他字典仍然可用。
// 全量清缓存会连版本键一起删除。重新建代时从 Redis 时间起算，不能复用旧读持有的 0/1。
const dictVersionLua = `local version = redis.call('GET', KEYS[1])
if not version then
  local now = redis.call('TIME')
  version = now[1] .. string.format('%06d', tonumber(now[2]))
  redis.call('SET', KEYS[1], version)
end
if ARGV[1] == 'invalidate' then
  redis.call('INCR', KEYS[1])
  for i = 2, #KEYS do redis.call('DEL', KEYS[i]) end
  return 1
end
return version`

const fillDictLua = `if redis.call('GET', KEYS[1]) ~= ARGV[1] then return 0 end
redis.call('SET', KEYS[2], ARGV[2], 'EX', ARGV[3])
return 1`

// invalidateDictCache 按受影响的字典类型失效共享 Redis 缓存（自动去重并忽略空值）
func (s *DictService) invalidateDictCache(dictTypes ...string) {
	if rds.Client == nil {
		return
	}
	seen := make(map[string]struct{}, len(dictTypes))
	keys := make([]string, 0, len(dictTypes))
	for _, dt := range dictTypes {
		if dt == "" {
			continue
		}
		if _, ok := seen[dt]; ok {
			continue
		}
		seen[dt] = struct{}{}
		keys = append(keys, rediskey.SysDict(dt))
	}
	if len(keys) == 0 {
		return
	}
	if err := s.AdvanceDictVersion(keys...); err != nil {
		dictLog.Warnf("invalidate dict cache failed keys=%v: %v", keys, err)
	}
}

func (s *DictService) AdvanceDictVersion(keys ...string) error {
	return rds.Client.Eval(context.Background(), dictVersionLua, append([]string{rediskey.SysDictVersion}, keys...), "invalidate").Err()
}

func (s *DictService) ListDataByType(dictType string) ([]basemodel.SysDictData, error) {
	// 先查 Redis 缓存（对齐 NestJS/Rust: 命中直接返回不续期，未命中回源 DB 后回填一次）
	ctx := context.Background()
	cacheKey := rediskey.SysDict(dictType)
	var version string
	if rds.Client != nil {
		cached, err := rds.Client.Get(ctx, cacheKey).Result()
		if err == nil && cached != "" {
			var list []basemodel.SysDictData
			if jsonErr := json.Unmarshal([]byte(cached), &list); jsonErr == nil {
				return list, nil
			}
		}
		version, err = rds.Client.Eval(ctx, dictVersionLua, []string{rediskey.SysDictVersion}, "read").Text()
		if err != nil {
			version = ""
		}
	}

	var list []basemodel.SysDictData
	err := s.DB.Table("sys_dict_data AS d").
		Joins("INNER JOIN sys_dict_type AS t ON t.dict_id = d.dict_type_dict_id AND t.status = '0'").
		Where("t.dict_type = ? AND d.status = '0'", dictType).
		Order("d.dict_sort").Find(&list).Error
	if err != nil {
		return nil, err
	}
	for i := range list {
		list[i].DictType = dictType
	}
	if version != "" {
		if data, jsonErr := json.Marshal(list); jsonErr == nil {
			_ = rds.Client.Eval(ctx, fillDictLua, []string{rediskey.SysDictVersion, cacheKey},
				version, data, int64(rediskey.TTLDictCache/time.Second)).Err()
		}
	}
	return list, nil
}

// GetTypeByID 根据 ID 获取字典类型
func (s *DictService) GetTypeByID(dictID int) (*basemodel.SysDictType, error) {
	var dt basemodel.SysDictType
	err := s.DB.Where("dict_id = ?", dictID).First(&dt).Error
	return &dt, err
}

// CreateType 创建字典类型
// dictTypeExists 字典类型是否已存在（excludeID>0 时排除自身，对齐 NestJS findByDictType）
func (s *DictService) dictTypeExists(dictType string, excludeID int) (bool, error) {
	q := s.DB.Model(&basemodel.SysDictType{}).Where("dict_type = ?", dictType)
	if excludeID > 0 {
		q = q.Where("dict_id != ?", excludeID)
	}
	var count int64
	err := q.Count(&count).Error
	return count > 0, err
}

func (s *DictService) CreateType(dt *basemodel.SysDictType) error {
	// 字典类型唯一校验（对齐 NestJS addOrUpdateType）
	if dup, err := s.dictTypeExists(dt.DictType, 0); err != nil {
		return err
	} else if dup {
		return fmt.Errorf("该字典类型已存在，请更换")
	}
	now := time.Now().UTC()
	dt.CreateTime = types.FlexTime{Time: now}
	dt.UpdateTime = types.FlexTime{Time: now}
	if err := s.DB.Create(dt).Error; err != nil {
		return err
	}
	s.invalidateDictCache(dt.DictType)
	return nil
}

// UpdateType 更新字典类型
func (s *DictService) UpdateType(dt *basemodel.SysDictType) error {
	// 字典类型唯一校验（排除自身，对齐 NestJS addOrUpdateType）
	if dup, err := s.dictTypeExists(dt.DictType, dt.DictID); err != nil {
		return err
	} else if dup {
		return fmt.Errorf("该字典类型已存在，请更换")
	}
	var existing basemodel.SysDictType
	if err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Select("dict_type").Where("dict_id = ?", dt.DictID).First(&existing).Error; err != nil && !errors.Is(err, gorm.ErrRecordNotFound) {
			return err
		}
		if err := tx.Model(&basemodel.SysDictType{}).Where("dict_id = ?", dt.DictID).Updates(map[string]interface{}{
			"dict_name":   dt.DictName,
			"dict_type":   dt.DictType,
			"status":      dt.Status,
			"remark":      dt.Remark,
			"update_by":   dt.UpdateBy,
			"update_time": time.Now().UTC(),
		}).Error; err != nil {
			return err
		}
		return nil
	}); err != nil {
		return err
	}
	s.invalidateDictCache(existing.DictType, dt.DictType)
	return nil
}

// DeleteTypes 删除字典类型（对齐 NestJS: 存在字典值时拒绝删除）
func (s *DictService) DeleteTypes(dictIDs []int) error {
	if len(dictIDs) == 0 {
		return nil
	}
	var existing []basemodel.SysDictType
	if err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Select("dict_id", "dict_name", "dict_type").
			Where("dict_id IN ?", dictIDs).Order("dict_id").Find(&existing).Error; err != nil {
			return err
		}
		var inUse []int
		if err := tx.Model(&basemodel.SysDictData{}).Where("dict_type_dict_id IN ?", dictIDs).
			Distinct().Pluck("dict_type_dict_id", &inUse).Error; err != nil {
			return err
		}
		if len(inUse) > 0 {
			used := make(map[int]bool, len(inUse))
			for _, id := range inUse {
				used[id] = true
			}
			var names []string
			for _, item := range existing {
				if used[item.DictID] {
					names = append(names, item.DictName)
				}
			}
			return fmt.Errorf("%s已分配,不能删除", strings.Join(names, ","))
		}
		return tx.Where("dict_id IN ?", dictIDs).Delete(&basemodel.SysDictType{}).Error
	}); err != nil {
		return err
	}
	affected := make([]string, 0, len(existing))
	for _, item := range existing {
		affected = append(affected, item.DictType)
	}
	s.invalidateDictCache(affected...)
	return nil
}

// OptionSelectTypes 获取所有字典类型（用于下拉选项）
func (s *DictService) OptionSelectTypes() ([]basemodel.SysDictType, error) {
	var list []basemodel.SysDictType
	err := s.DB.Order("dict_id").Find(&list).Error
	return list, err
}

// ListData 分页查询字典数据
func (s *DictService) ListData(dictType, dictLabel, status string, pageNum, pageSize int) ([]basemodel.SysDictData, int64, error) {
	var list []basemodel.SysDictData
	var total int64
	q := s.DB.Table("sys_dict_data AS d")
	if dictType != "" {
		q = q.Joins("INNER JOIN sys_dict_type AS t ON t.dict_id = d.dict_type_dict_id").
			Where("t.dict_type = ?", dictType)
	}
	if dictLabel != "" {
		q = q.Where("d.dict_label LIKE ?", "%"+dictLabel+"%")
	}
	if status != "" {
		q = q.Where("d.status = ?", status)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("d.dict_sort").Offset((pageNum - 1) * pageSize).Limit(pageSize).Find(&list).Error
	if dictType != "" {
		for i := range list {
			list[i].DictType = dictType
		}
	}
	return list, total, err
}

// GetDataByCode 根据 dictCode 获取字典数据（含 dictType 字符串）
func (s *DictService) GetDataByCode(dictCode int) (*basemodel.SysDictData, error) {
	var dd basemodel.SysDictData
	err := s.DB.Where("dict_data = ?", dictCode).First(&dd).Error
	if err != nil {
		return nil, err
	}
	if dd.DictTypeID != nil {
		var dictType string
		s.DB.Table("sys_dict_type").Select("dict_type").Where("dict_id = ?", *dd.DictTypeID).Take(&dictType)
		dd.DictType = dictType
	}
	return &dd, nil
}

// CreateData 创建字典数据（前端传 dictType 字符串，转为 FK）
// dictDataExists 同字典类型下数据键值是否已存在（excludeCode>0 时排除自身，对齐 NestJS getDictDataByTypeOrValue）
func (s *DictService) dictDataExists(dictTypeID *int, dictValue string, excludeCode int) (bool, error) {
	q := s.DB.Model(&basemodel.SysDictData{}).Where("dict_value = ?", dictValue)
	if dictTypeID != nil {
		q = q.Where("dict_type_dict_id = ?", *dictTypeID)
	}
	if excludeCode > 0 {
		q = q.Where("dict_data != ?", excludeCode)
	}
	var count int64
	err := q.Count(&count).Error
	return count > 0, err
}

func (s *DictService) CreateData(dd *basemodel.SysDictData) error {
	if err := s.DB.Transaction(func(tx *gorm.DB) error {
		writer := NewDictService(tx)
		if err := writer.resolveDictTypeFK(dd); err != nil {
			return err
		}
		// 字典类型必填（对齐 NestJS dictType 必填；防 orphan 数据 + 保证唯一校验按类型隔离）
		if dd.DictTypeID == nil {
			return fmt.Errorf("字典类型不能为空")
		}
		// 数据键值唯一校验（对齐 NestJS addOrUpdateDictData）
		if dup, err := writer.dictDataExists(dd.DictTypeID, dd.DictValue, 0); err != nil {
			return err
		} else if dup {
			return fmt.Errorf("该数据键值已存在，请更换")
		}
		now := time.Now().UTC()
		dd.CreateTime = types.FlexTime{Time: now}
		dd.UpdateTime = types.FlexTime{Time: now}
		return tx.Create(dd).Error
	}); err != nil {
		return err
	}
	s.invalidateDictCache(dd.DictType)
	return nil
}

// UpdateData 更新字典数据
func (s *DictService) UpdateData(dd *basemodel.SysDictData) error {
	var oldDictType, newDictType string
	if err := s.DB.Transaction(func(tx *gorm.DB) error {
		writer := NewDictService(tx)
		// 先排他锁定数据行，再共享锁定归属类型，反向移动不互相等待类型写锁。
		var old basemodel.SysDictData
		if err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Select("dict_type_dict_id").
			Where("dict_data = ?", dd.DictCode).Take(&old).Error; err != nil {
			return err
		}
		if old.DictTypeID != nil {
			if err := tx.Clauses(clause.Locking{Strength: "SHARE"}).Table("sys_dict_type").Select("dict_type").
				Where("dict_id = ?", *old.DictTypeID).Take(&oldDictType).Error; err != nil && !errors.Is(err, gorm.ErrRecordNotFound) {
				return err
			}
		}
		if err := writer.resolveDictTypeFK(dd); err != nil {
			return err
		}
		// 数据键值唯一校验（排除自身，对齐 NestJS addOrUpdateDictData）
		if dup, err := writer.dictDataExists(dd.DictTypeID, dd.DictValue, dd.DictCode); err != nil {
			return err
		} else if dup {
			return fmt.Errorf("该数据键值已存在，请更换")
		}
		updates := map[string]interface{}{
			"dict_label":        dd.DictLabel,
			"dict_value":        dd.DictValue,
			"dict_sort":         dd.DictSort,
			"dict_type_dict_id": dd.DictTypeID,
			"css_class":         dd.CSSClass,
			"list_class":        dd.ListClass,
			"is_default":        dd.IsDefault,
			"status":            dd.Status,
			"update_time":       time.Now().UTC(),
		}
		if dd.Remark != "" {
			updates["remark"] = dd.Remark
		}
		newDictType = dd.DictType
		if newDictType == "" && dd.DictTypeID != nil {
			if err := tx.Clauses(clause.Locking{Strength: "SHARE"}).Table("sys_dict_type").Select("dict_type").
				Where("dict_id = ?", *dd.DictTypeID).Take(&newDictType).Error; err != nil {
				return err
			}
		}
		return tx.Model(&basemodel.SysDictData{}).Where("dict_data = ?", dd.DictCode).Updates(updates).Error
	}); err != nil {
		return err
	}
	s.invalidateDictCache(oldDictType, newDictType)
	return nil
}

// resolveDictTypeFK 从 DictType 字符串解析 FK（dictType 有值时总是重新解析）
func (s *DictService) resolveDictTypeFK(dd *basemodel.SysDictData) error {
	if dd.DictType != "" {
		var dictID int
		if err := s.DB.Clauses(clause.Locking{Strength: "SHARE"}).Table("sys_dict_type").Select("dict_id").Where("dict_type = ?", dd.DictType).Take(&dictID).Error; err != nil {
			return fmt.Errorf("字典类型不存在: %s", dd.DictType)
		}
		dd.DictTypeID = &dictID
	}
	return nil
}

// DeleteData 删除字典数据
func (s *DictService) DeleteData(dictCodes []int) error {
	if len(dictCodes) == 0 {
		return nil
	}
	var affectedTypes []string
	if err := s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Table("sys_dict_data AS d").
			Joins("INNER JOIN sys_dict_type AS t ON t.dict_id = d.dict_type_dict_id").
			Select("t.dict_type").
			Where("d.dict_data IN ?", dictCodes).
			Pluck("t.dict_type", &affectedTypes).Error; err != nil {
			return err
		}
		if err := tx.Where("dict_data IN ?", dictCodes).Delete(&basemodel.SysDictData{}).Error; err != nil {
			return err
		}
		return nil
	}); err != nil {
		return err
	}
	s.invalidateDictCache(affectedTypes...)
	return nil
}

// ========== ConfigService ==========

type ConfigService struct {
	DB *gorm.DB
}

func NewConfigService(db *gorm.DB) *ConfigService {
	return &ConfigService{DB: db}
}

func (s *ConfigService) List(opts dto.ConfigListOpts) ([]basemodel.SysConfig, int64, error) {
	var list []basemodel.SysConfig
	var total int64
	q := s.DB.Model(&basemodel.SysConfig{})
	if opts.ConfigName != "" {
		q = q.Where("config_name LIKE ?", "%"+opts.ConfigName+"%")
	}
	if opts.ConfigKey != "" {
		q = q.Where("config_key LIKE ?", "%"+opts.ConfigKey+"%")
	}
	if opts.ConfigType != "" {
		q = q.Where("config_type = ?", opts.ConfigType)
	}
	if b, ok := utils.BizBeginToUtc(opts.BeginTime); ok {
		q = q.Where("create_time >= ?", b)
	}
	if e, ok := utils.BizEndExclusiveToUtc(opts.EndTime); ok {
		q = q.Where("create_time < ?", e)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Offset((opts.PageNum - 1) * opts.PageSize).Limit(opts.PageSize).Find(&list).Error
	return list, total, err
}

func (s *ConfigService) GetByKey(configKey string) (string, error) {
	var cfg basemodel.SysConfig
	err := s.DB.Where("config_key = ?", configKey).First(&cfg).Error
	if err != nil {
		if err == gorm.ErrRecordNotFound {
			return "", nil
		}
		return "", err
	}
	return cfg.ConfigValue, nil
}

// GetByID 根据 ID 获取配置
func (s *ConfigService) GetByID(configID int) (*basemodel.SysConfig, error) {
	var cfg basemodel.SysConfig
	err := s.DB.Where("config_id = ?", configID).First(&cfg).Error
	return &cfg, err
}

// Create 创建配置
func (s *ConfigService) Create(cfg *basemodel.SysConfig) error {
	var count int64
	if err := s.DB.Model(&basemodel.SysConfig{}).Where("config_key = ?", cfg.ConfigKey).Count(&count).Error; err != nil {
		return err
	}
	if count > 0 {
		return fmt.Errorf("参数键值已存在，请更换")
	}
	now := time.Now().UTC()
	cfg.CreateTime = types.FlexTime{now}
	cfg.UpdateTime = types.FlexTime{now}
	if err := s.DB.Create(cfg).Error; err != nil {
		return err
	}
	rds.Client.Del(context.Background(), rediskey.SysConfig(cfg.ConfigKey))
	return s.broadcastConfigChange()
}

// Update 更新配置
func (s *ConfigService) Update(cfg *basemodel.SysConfig) error {
	var count int64
	if err := s.DB.Model(&basemodel.SysConfig{}).Where("config_key = ? AND config_id != ?", cfg.ConfigKey, cfg.ConfigID).Count(&count).Error; err != nil {
		return err
	}
	if count > 0 {
		return fmt.Errorf("参数键值已存在，请更换")
	}
	var existing basemodel.SysConfig
	if err := s.DB.Select("config_key").Where("config_id = ?", cfg.ConfigID).First(&existing).Error; err != nil {
		return err
	}
	if err := s.DB.Model(&basemodel.SysConfig{}).Where("config_id = ?", cfg.ConfigID).Updates(map[string]interface{}{
		"config_name":  cfg.ConfigName,
		"config_key":   cfg.ConfigKey,
		"config_value": cfg.ConfigValue,
		"config_type":  cfg.ConfigType,
		"remark":       cfg.Remark,
		"update_by":    cfg.UpdateBy,
		"update_time":  time.Now().UTC(),
	}).Error; err != nil {
		return err
	}
	if existing.ConfigKey != "" && existing.ConfigKey != cfg.ConfigKey {
		rds.Client.Del(context.Background(), rediskey.SysConfig(existing.ConfigKey))
	}
	rds.Client.Del(context.Background(), rediskey.SysConfig(cfg.ConfigKey))
	return s.broadcastConfigChange()
}

// DeleteConfigs 删除配置
func (s *ConfigService) DeleteConfigs(configIDs []int) error {
	var configs []basemodel.SysConfig
	s.DB.Where("config_id IN ?", configIDs).Select("config_key").Find(&configs)
	if err := s.DB.Where("config_id IN ?", configIDs).Delete(&basemodel.SysConfig{}).Error; err != nil {
		return err
	}
	ctx := context.Background()
	for _, c := range configs {
		rds.Client.Del(ctx, rediskey.SysConfig(c.ConfigKey))
	}
	return s.broadcastConfigChange()
}

// broadcastConfigChange 通知所有进程刷新配置（对齐 Rust incr+publish 链路）
func (s *ConfigService) broadcastConfigChange() error {
	ctx := context.Background()
	version, err := rds.Client.Incr(ctx, rediskey.ConfigVersion).Result()
	if err != nil {
		return err
	}
	if err := rds.Client.Publish(ctx, rediskey.ConfigRefreshChannel, strconv.FormatInt(version, 10)).Err(); err != nil {
		return err
	}
	return nil
}
