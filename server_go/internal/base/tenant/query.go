package tenant

import (
	"fmt"

	"github.com/gin-gonic/gin"
	"gorm.io/gorm"
)

// 租户感知查询 helper，对齐 NestJS tenant_repository。
// 非强制：service 显式调用；isIgnore 或无上下文租户号时为 no-op。
// 多租户关闭时 IsEnabled()=false，中间件已置 ignore，故同样 no-op。

// ApplyTenant 给查询追加 tenant_id = ? 条件（SELECT/UPDATE/DELETE 通用，GORM 链式）
func ApplyTenant(c *gin.Context, db *gorm.DB) *gorm.DB {
	if c == nil || IsIgnore(c) {
		return db
	}
	tenantID, ok := GetTenantID(c)
	if !ok {
		return db
	}
	return db.Where("tenant_id = ?", tenantID)
}

// TenantIDForWrite 返回写入时应落库的 tenant_id；第二返回值 false 表示不应写该列（ignore/无上下文）
func TenantIDForWrite(c *gin.Context) (int, bool) {
	if c == nil || IsIgnore(c) {
		return 0, false
	}
	return GetTenantID(c)
}

// TenantFilter 返回 service 层按值过滤用的 *tenant_id（nil=不过滤），供 by-id 增删改查防跨租户
func TenantFilter(c *gin.Context) *int {
	if tid, ok := TenantIDForWrite(c); ok {
		return &tid
	}
	return nil
}

// CurrentTenantAllowedMenuIDs 返回当前租户套餐可用菜单（对齐 NestJS currentTenantAllowedMenuIds）
// restricted=false 表示不限（系统租户/忽略/多租户关闭），调用方应跳过裁剪
func CurrentTenantAllowedMenuIDs(c *gin.Context, allowedFn func(tenantID int) ([]int, error)) (ids []int, restricted bool, err error) {
	if c == nil || IsIgnore(c) || !IsEnabled() {
		return nil, false, nil
	}
	tenantID, ok := GetTenantID(c)
	if !ok || tenantID == 0 {
		return nil, false, nil
	}
	allowed, e := allowedFn(tenantID)
	if e != nil {
		return nil, false, e
	}
	if allowed == nil {
		return nil, false, nil
	}
	return allowed, true, nil
}

// AssertMenusInPackage 校验所选菜单在当前租户套餐范围内（对齐 NestJS RoleService.assertMenusInTenantPackage）
// allowedFn 返回租户允许的菜单 ID；nil 表示无限制（对齐 NestJS getTenantAllowedMenuIds 仅 tenantId=0 时返回 null）
// ignore/多租户关闭/系统租户(0) 时跳过校验
func AssertMenusInPackage(c *gin.Context, allowedFn func(tenantID int) ([]int, error), menuIDs []int) error {
	if c == nil || IsIgnore(c) || !IsEnabled() {
		return nil
	}
	tenantID, ok := GetTenantID(c)
	if !ok || tenantID == 0 {
		return nil
	}
	allowed, err := allowedFn(tenantID)
	if err != nil {
		return err
	}
	if allowed == nil {
		return nil
	}
	allowedSet := make(map[int]bool, len(allowed))
	for _, id := range allowed {
		allowedSet[id] = true
	}
	for _, id := range menuIDs {
		if !allowedSet[id] {
			return fmt.Errorf("所选菜单超出当前租户套餐范围")
		}
	}
	return nil
}
