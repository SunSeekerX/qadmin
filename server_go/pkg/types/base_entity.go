package types

import (
	"database/sql/driver"
	"fmt"
	"strings"
	"time"

	"gorm.io/gorm"

	"server_go/pkg/utils"
)

// FlexTime 兼容多种 JSON 时间格式的 time.Time 包装
type FlexTime struct {
	time.Time
}

func (ft *FlexTime) UnmarshalJSON(data []byte) error {
	s := strings.Trim(string(data), "\"")
	if s == "" || s == "null" {
		ft.Time = time.Time{}
		return nil
	}
	for _, layout := range []string{
		time.RFC3339,
		"2006-01-02T15:04:05",
		utils.TimeFormatDateTime,
		utils.TimeFormatDate,
	} {
		if t, err := time.Parse(layout, s); err == nil {
			ft.Time = t
			return nil
		}
	}
	return fmt.Errorf("FlexTime: cannot parse %q as time", s)
}

func (ft FlexTime) MarshalJSON() ([]byte, error) {
	if ft.Time.IsZero() {
		return []byte("null"), nil
	}
	return ft.Time.MarshalJSON()
}

func (ft FlexTime) Value() (driver.Value, error) {
	if ft.Time.IsZero() {
		return nil, nil
	}
	return ft.Time, nil
}

func (ft *FlexTime) Scan(value interface{}) error {
	if value == nil {
		ft.Time = time.Time{}
		return nil
	}
	switch v := value.(type) {
	case time.Time:
		ft.Time = v
	case []byte:
		t, err := time.Parse(utils.TimeFormatDateTime, string(v))
		if err != nil {
			return err
		}
		ft.Time = t
	case string:
		t, err := time.Parse(utils.TimeFormatDateTime, v)
		if err != nil {
			return err
		}
		ft.Time = t
	}
	return nil
}

// BaseEntity 对应 NestJS 的 BaseEntity，业务表继承
type BaseEntity struct {
	CreateTime FlexTime `gorm:"column:create_time;type:datetime" json:"createTime"`
	UpdateTime FlexTime `gorm:"column:update_time;type:datetime" json:"updateTime"`
	CreateBy   string   `gorm:"column:create_by;size:30;default:''" json:"createBy"`
	UpdateBy   string   `gorm:"column:update_by;size:30;default:''" json:"updateBy"`
	Remark     string   `gorm:"column:remark;default:''" json:"remark"`
}

func (b *BaseEntity) BeforeCreate(tx *gorm.DB) error {
	now := time.Now().UTC()
	b.CreateTime = FlexTime{now}
	b.UpdateTime = FlexTime{now}
	return nil
}

func (b *BaseEntity) BeforeUpdate(tx *gorm.DB) error {
	b.UpdateTime = FlexTime{time.Now().UTC()}
	return nil
}

// SysBaseEntity 系统管理表继承（无 version 列）
type SysBaseEntity struct {
	CreateTime FlexTime `gorm:"column:create_time;type:datetime" json:"createTime"`
	UpdateTime FlexTime `gorm:"column:update_time;type:datetime" json:"updateTime"`
	CreateBy   string   `gorm:"column:create_by;size:30;default:''" json:"createBy"`
	UpdateBy   string   `gorm:"column:update_by;size:30;default:''" json:"updateBy"`
	Remark     string   `gorm:"column:remark;default:''" json:"remark"`
}

func (b *SysBaseEntity) BeforeCreate(tx *gorm.DB) error {
	now := time.Now().UTC()
	b.CreateTime = FlexTime{now}
	b.UpdateTime = FlexTime{now}
	return nil
}

func (b *SysBaseEntity) BeforeUpdate(tx *gorm.DB) error {
	b.UpdateTime = FlexTime{time.Now().UTC()}
	return nil
}
