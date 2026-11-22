package model

import "server_go/pkg/types"

// SensitiveWord 敏感词表 sensitive_word（全局共享，不隔离租户），对齐 NestJS SensitiveWord
type SensitiveWord struct {
	ID     int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Word   string `gorm:"column:word;size:64" json:"word"`
	Status string `gorm:"column:status;size:1;default:0" json:"status"`
	types.BaseEntity
}

func (SensitiveWord) TableName() string { return "sensitive_word" }
