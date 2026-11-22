package tenant

import (
	"errors"
	"fmt"
	"sort"
	"time"

	"gorm.io/gorm"

	"server_go/internal/base/tenant/model"
	"server_go/pkg/types"
)

// PackageService 租户套餐服务，对齐 NestJS TenantPackageService
type PackageService struct{ DB *gorm.DB }

func NewPackageService(db *gorm.DB) *PackageService { return &PackageService{DB: db} }

// AddPackage 新增套餐
func (s *PackageService) AddPackage(name, status string, menuIDs []int) error {
	if err := s.validNameDuplicate(name, 0); err != nil {
		return err
	}
	now := time.Now().UTC()
	pkg := model.SysTenantPackage{
		Name:    name,
		Status:  defaultStr(status, "0"),
		MenuIDs: types.IntArray(menuIDs),
	}
	pkg.CreateTime = types.FlexTime{Time: now}
	pkg.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Create(&pkg).Error
}

// UpdatePackage 编辑套餐，菜单变化时通过 onMenuChange 级联
func (s *PackageService) UpdatePackage(packageID int, name, status string, menuIDs []int, onMenuChange func(packageID int, menuIDs []int) error) error {
	old, err := s.FindByID(packageID)
	if err != nil {
		return err
	}
	if old == nil {
		return errors.New("套餐不存在")
	}
	if err := s.validNameDuplicate(name, packageID); err != nil {
		return err
	}
	menuChanged := !sortedEqual(old.MenuIDs, menuIDs)
	fields := map[string]any{
		"name":        name,
		"status":      status,
		"menu_ids":    types.IntArray(menuIDs),
		"update_time": time.Now().UTC(),
	}
	if err := s.DB.Model(&model.SysTenantPackage{}).Where("package_id = ?", packageID).Updates(fields).Error; err != nil {
		return err
	}
	if menuChanged && onMenuChange != nil {
		return onMenuChange(packageID, menuIDs)
	}
	return nil
}

// List 分页查询套餐
func (s *PackageService) List(name, status string, skip, take int) ([]model.SysTenantPackage, int64, error) {
	var rows []model.SysTenantPackage
	var total int64
	q := s.DB.Model(&model.SysTenantPackage{}).Where("del_flag = '0'")
	if name != "" {
		q = q.Where("name LIKE ?", "%"+name+"%")
	}
	if status != "" {
		q = q.Where("status = ?", status)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("create_time ASC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

// ListEnabled 启用套餐列表（新增/编辑租户下拉用）
func (s *PackageService) ListEnabled() ([]map[string]any, error) {
	var rows []model.SysTenantPackage
	err := s.DB.Select("package_id", "name").
		Where("del_flag = '0' AND status = '0'").Order("create_time ASC").Find(&rows).Error
	if err != nil {
		return nil, err
	}
	out := make([]map[string]any, 0, len(rows))
	for _, p := range rows {
		out = append(out, map[string]any{"packageId": p.PackageID, "name": p.Name})
	}
	return out, nil
}

// FindByID 通过 id 查询
func (s *PackageService) FindByID(packageID int) (*model.SysTenantPackage, error) {
	var p model.SysTenantPackage
	err := s.DB.Where("package_id = ? AND del_flag = '0'", packageID).First(&p).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	return &p, nil
}

// ValidPackage 校验套餐合法（存在/未停用），返回套餐
func (s *PackageService) ValidPackage(packageID int) (*model.SysTenantPackage, error) {
	pkg, err := s.FindByID(packageID)
	if err != nil {
		return nil, err
	}
	if pkg == nil {
		return nil, errors.New("租户套餐不存在")
	}
	if pkg.Status == "1" {
		return nil, fmt.Errorf("套餐【%s】已被停用", pkg.Name)
	}
	return pkg, nil
}

// Delete 删除套餐：删除前校验无租户在用，防悬空 package_id
func (s *PackageService) Delete(packageIDs []int, updateBy string, countInUse func(packageID int) (int64, error)) error {
	for _, id := range packageIDs {
		used, err := countInUse(id)
		if err != nil {
			return err
		}
		if used > 0 {
			pkg, _ := s.FindByID(id)
			name := fmt.Sprintf("%d", id)
			if pkg != nil {
				name = pkg.Name
			}
			return fmt.Errorf("套餐【%s】仍被 %d 个租户使用，无法删除", name, used)
		}
	}
	return s.DB.Model(&model.SysTenantPackage{}).Where("package_id IN ?", packageIDs).
		Updates(map[string]any{"del_flag": "2", "update_by": updateBy, "update_time": time.Now().UTC()}).Error
}

func (s *PackageService) validNameDuplicate(name string, excludeID int) error {
	var p model.SysTenantPackage
	err := s.DB.Where("name = ? AND del_flag = '0'", name).First(&p).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil
	}
	if err != nil {
		return err
	}
	if p.PackageID != excludeID {
		return errors.New("套餐名已存在，请更换")
	}
	return nil
}

// sortedEqual 判断两个 int 切片排序后是否相等（套餐菜单是否变更）
func sortedEqual(a types.IntArray, b []int) bool {
	if len(a) != len(b) {
		return false
	}
	ca := append([]int(nil), a...)
	cb := append([]int(nil), b...)
	sort.Ints(ca)
	sort.Ints(cb)
	for i := range ca {
		if ca[i] != cb[i] {
			return false
		}
	}
	return true
}
