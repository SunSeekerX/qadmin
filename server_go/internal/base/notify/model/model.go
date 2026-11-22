package model

import "server_go/pkg/types"

// NotifyTemplate 站内信模板 notify_template，对齐 NestJS NotifyTemplate
type NotifyTemplate struct {
	ID       int    `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	Name     string `gorm:"column:name;size:64" json:"name"`
	Code     string `gorm:"column:code;size:64" json:"code"`
	Nickname string `gorm:"column:nickname;size:64;default:''" json:"nickname"`
	Content  string `gorm:"column:content;type:text" json:"content"`
	Type     string `gorm:"column:type;size:32;default:system" json:"type"`
	Status   string `gorm:"column:status;size:1;default:0" json:"status"`
	types.SysBaseEntity
}

func (NotifyTemplate) TableName() string { return "notify_template" }

// NotifyMessage 站内信消息 notify_message，对齐 NestJS NotifyMessage
type NotifyMessage struct {
	ID               int             `gorm:"column:id;primaryKey;autoIncrement" json:"id"`
	UserID           int             `gorm:"column:user_id;default:0" json:"userId"`
	TemplateID       int             `gorm:"column:template_id;default:0" json:"templateId"`
	TemplateCode     string          `gorm:"column:template_code;size:64;default:''" json:"templateCode"`
	TemplateNickname string          `gorm:"column:template_nickname;size:64;default:''" json:"templateNickname"`
	TemplateContent  string          `gorm:"column:template_content;type:text" json:"templateContent"`
	TemplateType     string          `gorm:"column:template_type;size:32;default:system" json:"templateType"`
	ReadStatus       string          `gorm:"column:read_status;size:1;default:0" json:"readStatus"`
	ReadTime         *types.FlexTime `gorm:"column:read_time" json:"readTime"`
	types.SysBaseEntity
}

func (NotifyMessage) TableName() string { return "notify_message" }
