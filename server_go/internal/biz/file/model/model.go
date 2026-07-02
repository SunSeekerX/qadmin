package model

import "server_go/pkg/types"

// FileConfig 文件存储配置 file_config，对齐 NestJS FileConfig。config 为存储参数 JSON
type FileConfig struct {
	ID      int           `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Name    string        `gorm:"column:name;size:64" json:"name"`
	Storage string        `gorm:"column:storage;size:16;default:local" json:"storage"`
	Config  types.JSONMap `gorm:"column:config;type:json" json:"config"`
	Master  string        `gorm:"column:master;size:1;default:0" json:"master"`
	types.SysBaseEntity
}

func (FileConfig) TableName() string { return "file_config" }

// FileRecord 文件记录 file，对齐 NestJS FileRecord
type FileRecord struct {
	ID       int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	ConfigID int    `gorm:"column:config_id;default:0" json:"configId"`
	Name     string `gorm:"column:name;size:255;default:''" json:"name"`
	Path     string `gorm:"column:path;size:512;default:''" json:"path"`
	URL      string `gorm:"column:url;size:1024;default:''" json:"url"`
	Type     string `gorm:"column:type;size:128;default:''" json:"type"`
	Size     int    `gorm:"column:size;default:0" json:"size"`
	types.SysBaseEntity
}

func (FileRecord) TableName() string { return "file" }
