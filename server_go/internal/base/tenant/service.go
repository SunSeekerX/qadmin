package tenant

import (
	"context"
	"errors"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/go-redis/redis/v8"
	"gorm.io/gorm"

	"server_go/internal/base/rediskey"
	"server_go/internal/base/tenant/model"
	"server_go/pkg/i18n"
	rds "server_go/pkg/redis"
	"server_go/pkg/types"
)

// TenantService 租户管理服务，对齐 NestJS TenantService。
// sys_tenant 自身不隔离（仅平台超管操作）。依赖 menu/role/user 服务在 createTenant 时建管理员，
// 这些跨服务装配由 routes 注入（见 deps）。
type TenantService struct {
	DB   *gorm.DB
	Pkg  *PackageService
	Deps TenantDeps
}

// TenantDeps 建租户时所需的跨模块能力（回调注入，避免租户与身份模块循环依赖）
type TenantDeps struct {
	// CreateTenantAdmin 在事务内为指定租户号建管理员角色+用户，返回新用户 ID
	CreateTenantAdmin func(tx *gorm.DB, tenantID int, username, password, createBy string, menuIDs []int) (int, error)
	// UpdateTenantRoleMenu 套餐菜单变更时级联更新某租户角色权限
	UpdateTenantRoleMenu func(tenantID int, menuIDs []int) error
}

func NewTenantService(db *gorm.DB, pkg *PackageService) *TenantService {
	return &TenantService{DB: db, Pkg: pkg}
}

// ValidTenant 校验租户合法（存在/未停用/未过期），返回 i18n 业务错误码。供 Guard、登录复用
func (s *TenantService) ValidTenant(tenantID int) error {
	if tenantID == model.PackageIDSystem {
		return nil // 系统租户（平台超管）始终合法
	}
	var t model.SysTenant
	err := s.DB.Where("tenant_id = ? AND del_flag = '0'", tenantID).First(&t).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return i18n.Biz("TENANT_NOT_EXIST", nil)
	}
	if err != nil {
		return err
	}
	if t.Status == "1" {
		return i18n.Biz("TENANT_DISABLED", map[string]any{"name": t.Name})
	}
	if t.ExpireTime != nil && !t.ExpireTime.Time.IsZero() && t.ExpireTime.Time.Before(time.Now()) {
		return i18n.Biz("TENANT_EXPIRED", map[string]any{"name": t.Name})
	}
	return nil
}

// GetSimpleList 启用租户列表（登录页下拉，公开）
func (s *TenantService) GetSimpleList() ([]map[string]any, error) {
	var rows []model.SysTenant
	err := s.DB.Select("tenant_id", "name").
		Where("del_flag = '0' AND status = '0'").
		Order("create_time ASC").Find(&rows).Error
	if err != nil {
		return nil, err
	}
	out := make([]map[string]any, 0, len(rows))
	for _, t := range rows {
		out = append(out, map[string]any{"tenantId": t.TenantID, "name": t.Name})
	}
	return out, nil
}

// GetTenantIDByWebsite 按绑定域名查启用租户编号（登录页按域名自动定位，公开）
func (s *TenantService) GetTenantIDByWebsite(website string) (*int, error) {
	if website == "" {
		return nil, nil
	}
	var t model.SysTenant
	err := s.DB.Select("tenant_id").
		Where("website = ? AND del_flag = '0' AND status = '0'", website).
		Order("tenant_id ASC").First(&t).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	return &t.TenantID, nil
}

// GetTenantIDByName 按租户名查启用租户编号（登录页按名取号，公开）
func (s *TenantService) GetTenantIDByName(name string) (*int, error) {
	if name == "" {
		return nil, nil
	}
	var t model.SysTenant
	err := s.DB.Select("tenant_id").
		Where("name = ? AND del_flag = '0' AND status = '0'", name).First(&t).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	return &t.TenantID, nil
}

// RegisterTenant 租户自助注册：开关 + 图形验证码 + 注册套餐，对齐 NestJS / Rust
func (s *TenantService) RegisterTenant(in RegisterTenantInput) (int, error) {
	enabled, err := s.readConfig("tenant_register_enabled")
	if err != nil {
		return 0, err
	}
	if enabled != "true" && enabled != "1" && enabled != "Y" {
		return 0, errors.New("租户注册未开放")
	}

	captchaKey := rediskey.CaptchaImg(in.UUID)
	stored, err := rds.Client.Get(context.Background(), captchaKey).Result()
	if err != nil && err != redis.Nil {
		return 0, err
	}
	_ = rds.Client.Del(context.Background(), captchaKey).Err()
	if stored == "" || stored != in.Code {
		return 0, errors.New("验证码错误")
	}

	packageIDStr, err := s.readConfig("tenant_register_package_id")
	if err != nil {
		return 0, err
	}
	packageID, _ := strconv.Atoi(strings.TrimSpace(packageIDStr))
	if packageID <= 0 {
		return 0, errors.New("租户注册套餐未配置")
	}

	add := CreateTenantInput{
		Name:          in.Name,
		ContactName:   in.ContactName,
		ContactMobile: in.ContactMobile,
		Website:       "",
		Status:        "0",
		PackageID:     packageID,
		AccountCount:  0,
		Username:      in.Username,
		Password:      in.Password,
	}
	return s.CreateTenant(add, "register")
}

// GetTenantIDList 全部启用租户编号（定时任务按租户遍历用）
func (s *TenantService) GetTenantIDList() ([]int, error) {
	var rows []model.SysTenant
	err := s.DB.Select("tenant_id").Where("del_flag = '0' AND status = '0'").Find(&rows).Error
	if err != nil {
		return nil, err
	}
	ids := make([]int, 0, len(rows))
	for _, t := range rows {
		ids = append(ids, t.TenantID)
	}
	return ids, nil
}

// GetTenantAllowedMenuIDs 某租户套餐可用菜单编号；系统租户(0)返回 nil 表示不受套餐限制
func (s *TenantService) GetTenantAllowedMenuIDs(tenantID int) ([]int, error) {
	if tenantID == 0 {
		return nil, nil
	}
	var t model.SysTenant
	if err := s.DB.Where("tenant_id = ? AND del_flag = '0'", tenantID).First(&t).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return []int{}, nil
		}
		return nil, err
	}
	pkg, err := s.Pkg.FindByID(t.PackageID)
	if err != nil || pkg == nil {
		return []int{}, err
	}
	return pkg.MenuIDs, nil
}

// List 分页查询租户
func (s *TenantService) List(name, status string, skip, take int) ([]model.SysTenant, int64, error) {
	var rows []model.SysTenant
	var total int64
	q := s.DB.Model(&model.SysTenant{}).Where("del_flag = '0'")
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

// FindByID 通过 id 查询
func (s *TenantService) FindByID(tenantID int) (*model.SysTenant, error) {
	var t model.SysTenant
	err := s.DB.Where("tenant_id = ? AND del_flag = '0'", tenantID).First(&t).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	return &t, nil
}

// CreateTenant 新增租户：同一事务内建租户 → 建管理员角色+用户 → 回填 contactUserId
func (s *TenantService) CreateTenant(in CreateTenantInput, createBy string) (int, error) {
	if in.Name == "" || utf8.RuneCountInString(in.Name) > 30 {
		return 0, errors.New("租户名长度应为1-30")
	}
	if in.Username == "" || utf8.RuneCountInString(in.Username) > 30 {
		return 0, errors.New("管理员账号长度应为1-30")
	}
	if in.Password == "" {
		return 0, errors.New("管理员密码不能为空")
	}
	if err := s.validNameDuplicate(in.Name, 0); err != nil {
		return 0, err
	}
	if err := s.validWebsiteDuplicate(in.Website, 0); err != nil {
		return 0, err
	}
	pkg, err := s.Pkg.ValidPackage(in.PackageID)
	if err != nil {
		return 0, err
	}

	now := time.Now().UTC()
	tenant := model.SysTenant{
		Name:          in.Name,
		ContactName:   in.ContactName,
		ContactMobile: in.ContactMobile,
		Website:       nilIfEmpty(in.Website),
		Status:        defaultStr(in.Status, "0"),
		PackageID:     in.PackageID,
		AccountCount:  in.AccountCount,
	}
	if in.ExpireTime != nil {
		ft := types.FlexTime{Time: *in.ExpireTime}
		tenant.ExpireTime = &ft
	}
	tenant.CreateBy = createBy
	tenant.UpdateBy = createBy
	tenant.CreateTime = types.FlexTime{Time: now}
	tenant.UpdateTime = types.FlexTime{Time: now}

	var tenantID int
	err = s.DB.Transaction(func(tx *gorm.DB) error {
		if err := tx.Create(&tenant).Error; err != nil {
			return err
		}
		tenantID = tenant.TenantID

		// 在同一事务内建管理员角色+用户并回填 contact_user_id，任一步失败整体回滚
		if s.Deps.CreateTenantAdmin != nil {
			userID, err := s.Deps.CreateTenantAdmin(tx, tenantID, in.Username, in.Password, createBy, pkg.MenuIDs)
			if err != nil {
				return err
			}
			if err := tx.Model(&model.SysTenant{}).Where("tenant_id = ?", tenantID).
				Updates(map[string]any{"contact_user_id": userID, "update_time": time.Now().UTC()}).Error; err != nil {
				return err
			}
		}
		return nil
	})
	if err != nil {
		return 0, err
	}
	return tenantID, nil
}

// UpdateTenant 编辑租户；套餐变化时级联更新该租户角色权限
func (s *TenantService) UpdateTenant(in UpdateTenantInput, updateBy string) error {
	old, err := s.FindByID(in.TenantID)
	if err != nil {
		return err
	}
	if old == nil {
		return errors.New("租户不存在")
	}
	if old.PackageID == model.PackageIDSystem {
		return errors.New("系统租户不允许修改")
	}
	if err := s.validNameDuplicate(in.Name, in.TenantID); err != nil {
		return err
	}
	if err := s.validWebsiteDuplicate(in.Website, in.TenantID); err != nil {
		return err
	}
	pkg, err := s.Pkg.ValidPackage(in.PackageID)
	if err != nil {
		return err
	}
	fields := map[string]any{
		"name":           in.Name,
		"contact_name":   in.ContactName,
		"contact_mobile": in.ContactMobile,
		"website":        nilIfEmpty(in.Website),
		"status":         in.Status,
		"package_id":     in.PackageID,
		"account_count":  in.AccountCount,
		"update_by":      updateBy,
		"update_time":    time.Now().UTC(),
	}
	if in.ExpireTimeSet {
		if in.ExpireTime != nil {
			fields["expire_time"] = *in.ExpireTime
		} else {
			fields["expire_time"] = nil
		}
	}
	if err := s.DB.Model(&model.SysTenant{}).Where("tenant_id = ?", in.TenantID).Updates(fields).Error; err != nil {
		return err
	}
	if old.PackageID != in.PackageID && s.Deps.UpdateTenantRoleMenu != nil {
		return s.Deps.UpdateTenantRoleMenu(in.TenantID, pkg.MenuIDs)
	}
	return nil
}

const tenantRemarkMaxRunes = 255

func appendDeletedWebsiteRemark(remark, website string) string {
	domain := strings.TrimSpace(website)
	if domain == "" {
		return remark
	}
	note := "[已删释放域名:" + domain + "]"
	base := strings.TrimSpace(remark)
	if base == "" {
		return truncateRunes(note, tenantRemarkMaxRunes)
	}
	combined := base + " " + note
	if utf8.RuneCountInString(combined) <= tenantRemarkMaxRunes {
		return combined
	}
	noteLen := utf8.RuneCountInString(note)
	maxPrefix := tenantRemarkMaxRunes - noteLen - 1
	if maxPrefix <= 0 {
		return truncateRunes(note, tenantRemarkMaxRunes)
	}
	return truncateRunes(base, maxPrefix) + " " + note
}

func truncateRunes(s string, maxRunes int) string {
	if maxRunes <= 0 {
		return ""
	}
	runes := []rune(s)
	if len(runes) <= maxRunes {
		return s
	}
	return string(runes[:maxRunes])
}

// DeleteTenant 删除租户（系统租户禁删，软删 del_flag=2 并释放 website、归档历史域名至 remark）
func (s *TenantService) DeleteTenant(tenantIDs []int, updateBy string) error {
	if len(tenantIDs) == 0 {
		return nil
	}
	now := time.Now().UTC()
	return s.DB.Transaction(func(tx *gorm.DB) error {
		var tenants []model.SysTenant
		if err := tx.Where("tenant_id IN ?", tenantIDs).Find(&tenants).Error; err != nil {
			return err
		}
		for _, t := range tenants {
			if t.PackageID == model.PackageIDSystem {
				return errors.New("系统租户不允许删除")
			}
		}
		for _, t := range tenants {
			releasedWebsite := ""
			if t.Website != nil {
				releasedWebsite = strings.TrimSpace(*t.Website)
			}
			if t.DelFlag == "2" && releasedWebsite == "" {
				continue
			}
			fields := map[string]any{
				"del_flag":    "2",
				"website":     nil,
				"update_by":   updateBy,
				"update_time": now,
			}
			if releasedWebsite != "" {
				fields["remark"] = appendDeletedWebsiteRemark(t.Remark, releasedWebsite)
			}
			if err := tx.Model(&model.SysTenant{}).Where("tenant_id = ?", t.TenantID).Updates(fields).Error; err != nil {
				return err
			}
		}
		return nil
	})
}

// CountByPackageID 统计仍在用某套餐的租户数（删套餐前校验）
func (s *TenantService) CountByPackageID(packageID int) (int64, error) {
	var n int64
	err := s.DB.Model(&model.SysTenant{}).Where("package_id = ? AND del_flag = '0'", packageID).Count(&n).Error
	return n, err
}

func (s *TenantService) readConfig(key string) (string, error) {
	cacheKey := rediskey.SysConfig(key)
	if v, err := rds.Client.Get(context.Background(), cacheKey).Result(); err == nil {
		return v, nil
	}
	var row struct {
		ConfigValue string `gorm:"column:config_value"`
	}
	err := s.DB.Table("sys_config").Select("config_value").Where("config_key = ?", key).First(&row).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return "", nil
	}
	if err != nil {
		return "", err
	}
	return row.ConfigValue, nil
}

// OnPackageMenuChange 套餐菜单变更入口，供 package service 级联调用
func (s *TenantService) OnPackageMenuChange(packageID int, menuIDs []int) error {
	var tenants []model.SysTenant
	if err := s.DB.Where("package_id = ? AND del_flag = '0'", packageID).Find(&tenants).Error; err != nil {
		return err
	}
	if s.Deps.UpdateTenantRoleMenu == nil {
		return nil
	}
	for _, t := range tenants {
		if err := s.Deps.UpdateTenantRoleMenu(t.TenantID, menuIDs); err != nil {
			return err
		}
	}
	return nil
}

func (s *TenantService) validNameDuplicate(name string, excludeID int) error {
	var t model.SysTenant
	err := s.DB.Where("name = ? AND del_flag = '0'", name).First(&t).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil
	}
	if err != nil {
		return err
	}
	if t.TenantID != excludeID {
		return errors.New("租户名已存在，请更换")
	}
	return nil
}

func (s *TenantService) validWebsiteDuplicate(website string, excludeID int) error {
	if website == "" {
		return nil
	}
	var t model.SysTenant
	// 与 DB 唯一索引 uk_website (website) 保持一致，不忽略 del_flag='2'
	err := s.DB.Where("website = ?", website).First(&t).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil
	}
	if err != nil {
		return err
	}
	if t.TenantID != excludeID {
		return errors.New("该域名已被其他租户绑定，请更换")
	}
	return nil
}

func defaultStr(v, def string) string {
	if v == "" {
		return def
	}
	return v
}

// nilIfEmpty 空字符串转 nil(*string)，使空 website 写 NULL（唯一索引 uk_website 允许多个 NULL，非空唯一）
func nilIfEmpty(s string) *string {
	if s == "" {
		return nil
	}
	return &s
}

// CreateTenantInput 新增租户入参
type CreateTenantInput struct {
	Name          string
	ContactName   string
	ContactMobile string
	Website       string
	Status        string
	PackageID     int
	ExpireTime    *time.Time
	AccountCount  int
	Username      string
	Password      string
}

type RegisterTenantInput struct {
	Name          string
	ContactName   string
	ContactMobile string
	Username      string
	Password      string
	Code          string
	UUID          string
}

// UpdateTenantInput 编辑租户入参
type UpdateTenantInput struct {
	TenantID      int
	Name          string
	ContactName   string
	ContactMobile string
	Website       string
	Status        string
	PackageID     int
	ExpireTimeSet bool
	ExpireTime    *time.Time
	AccountCount  int
}
