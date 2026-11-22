package model

import "server_go/pkg/types"

// 系统内置租户的套餐编号标识（平台超管所在租户 tenant_id=0 亦 package_id=0）
const PackageIDSystem = 0

// SysTenant 租户表 sys_tenant，对齐 NestJS Tenant
// 自身不隔离（@TenantIgnore），仅平台超管可操作
type SysTenant struct {
	TenantID      int             `gorm:"column:tenant_id;primaryKey;autoIncrement" json:"tenantId"`
	Name          string          `gorm:"column:name;size:30" json:"name"`
	ContactName   string          `gorm:"column:contact_name;size:30;default:''" json:"contactName"`
	ContactMobile string          `gorm:"column:contact_mobile;size:30;default:''" json:"contactMobile"`
	Website       *string         `gorm:"column:website;size:63" json:"website"`
	ContactUserID *int            `gorm:"column:contact_user_id" json:"contactUserId"`
	Status        string          `gorm:"column:status;size:1;default:0" json:"status"`
	PackageID     int             `gorm:"column:package_id;default:0" json:"packageId"`
	ExpireTime    *types.FlexTime `gorm:"column:expire_time" json:"expireTime"`
	AccountCount  int             `gorm:"column:account_count;default:0" json:"accountCount"`
	DelFlag       string          `gorm:"column:del_flag;size:1;default:0" json:"-"`
	types.SysBaseEntity
}

func (SysTenant) TableName() string { return "sys_tenant" }

// SysTenantPackage 租户套餐表 sys_tenant_package，对齐 NestJS TenantPackage
type SysTenantPackage struct {
	PackageID int            `gorm:"column:package_id;primaryKey;autoIncrement" json:"packageId"`
	Name      string         `gorm:"column:name;size:30" json:"name"`
	Status    string         `gorm:"column:status;size:1;default:0" json:"status"`
	MenuIDs   types.IntArray `gorm:"column:menu_ids;type:json" json:"menuIds"`
	DelFlag   string         `gorm:"column:del_flag;size:1;default:0" json:"-"`
	types.SysBaseEntity
}

func (SysTenantPackage) TableName() string { return "sys_tenant_package" }
