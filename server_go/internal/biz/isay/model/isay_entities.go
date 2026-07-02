package isaymodel

import "server_go/pkg/types"

type BizIsay struct {
	ID      int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Content string `gorm:"column:content;type:text" json:"content"`
	Status  string `gorm:"column:status;type:char(1);default:'0'" json:"status"`
	types.BaseEntity
}

func (BizIsay) TableName() string { return "biz_isay" }
