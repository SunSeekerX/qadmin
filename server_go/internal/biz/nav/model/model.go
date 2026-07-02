package model

import "server_go/pkg/types"

// 导航分类表 biz_nav_category，对齐 NestJS modules_biz/nav Category
// 全局共享（无 tenant_id），业务表继承 BaseEntity
type BizNavCategory struct {
	types.BaseEntity
	ID   int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Name string `gorm:"column:name;size:50;not null" json:"name"`
	Sort int    `gorm:"column:sort;not null;default:0" json:"sort"`
}

func (BizNavCategory) TableName() string { return "biz_nav_category" }

// 导航网站表 biz_nav_website，对齐 NestJS Website
// 注意：FK 列在 DB 中字面量为 categoryId（驼峰，非 category_id）
type BizNavWebsite struct {
	types.BaseEntity
	ID          int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Name        string `gorm:"column:name;size:100;not null" json:"name"`
	Description string `gorm:"column:description;size:200;not null;default:''" json:"description"`
	URL         string `gorm:"column:url;size:255;not null" json:"url"`
	Color       string `gorm:"column:color;size:7" json:"color"`
	Sort        int    `gorm:"column:sort;not null;default:0" json:"sort"`
	CategoryID  int    `gorm:"column:categoryId;not null" json:"categoryId"`
}

func (BizNavWebsite) TableName() string { return "biz_nav_website" }
